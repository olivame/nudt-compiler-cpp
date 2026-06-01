#include "ir/IR.h"

#include <algorithm>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ir {
namespace {

struct NaturalLoop {
  BasicBlock* header = nullptr;
  BasicBlock* latch = nullptr;
  BasicBlock* preheader = nullptr;
  std::unordered_set<BasicBlock*> blocks;
};

bool IsSafeDivOrMod(const Instruction& inst) {
  if (inst.GetOpcode() != Opcode::Div && inst.GetOpcode() != Opcode::Mod) {
    return false;
  }
  auto* bin = dynamic_cast<const BinaryInst*>(&inst);
  if (!bin || !bin->GetType() || !bin->GetType()->IsInt32()) {
    return false;
  }
  auto* rhs = dynamic_cast<ConstantInt*>(bin->GetRhs());
  return rhs && rhs->GetValue() != 0;
}

bool IsRowBaseGEP(const GEPInst& gep) {
  auto* ptr = gep.GetPtr();
  if (!ptr || !ptr->GetType() || !ptr->GetType()->IsPointer()) {
    return false;
  }
  auto pointed = ptr->GetType()->GetPointedType();
  if (!pointed || !pointed->IsArray()) {
    return false;
  }

  const auto indices = gep.GetIndices();
  if (indices.size() == 1) {
    return true;
  }

  if (indices.size() == 2) {
    auto* first = dynamic_cast<ConstantInt*>(indices[0]);
    return first && first->GetValue() == 0 && pointed->GetElementType() &&
           pointed->GetElementType()->IsArray();
  }
  return false;
}

bool IsHoistableInstruction(const Instruction& inst) {
  switch (inst.GetOpcode()) {
    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::Mul:
    case Opcode::Neg:
    case Opcode::Cmp:
    case Opcode::FCmp:
    case Opcode::Zext:
    case Opcode::SIToFP:
    case Opcode::FPToSI:
      return true;
    case Opcode::GEP:
      return IsRowBaseGEP(static_cast<const GEPInst&>(inst));
    case Opcode::Div:
    case Opcode::Mod:
      return IsSafeDivOrMod(inst);
    default:
      return false;
  }
}

bool IsDefinedInLoop(Value* value, const NaturalLoop& loop) {
  auto* inst = dynamic_cast<Instruction*>(value);
  return inst && inst->GetParent() && loop.blocks.count(inst->GetParent()) != 0U;
}

bool HasLoopInvariantOperands(const Instruction& inst, const NaturalLoop& loop) {
  for (size_t i = 0; i < inst.GetNumOperands(); ++i) {
    if (IsDefinedInLoop(inst.GetOperand(i), loop)) {
      return false;
    }
  }
  return true;
}

void AddLoopBlock(BasicBlock* block, NaturalLoop& loop,
                  std::vector<BasicBlock*>& worklist) {
  if (block && loop.blocks.insert(block).second) {
    worklist.push_back(block);
  }
}

NaturalLoop BuildNaturalLoop(BasicBlock* header, BasicBlock* latch) {
  NaturalLoop loop;
  loop.header = header;
  loop.latch = latch;
  loop.blocks.insert(header);

  std::vector<BasicBlock*> worklist;
  AddLoopBlock(latch, loop, worklist);
  while (!worklist.empty()) {
    auto* block = worklist.back();
    worklist.pop_back();
    for (auto* pred : block->GetPredecessors()) {
      if (pred != header) {
        AddLoopBlock(pred, loop, worklist);
      }
    }
  }
  return loop;
}

bool SelectPreheader(NaturalLoop& loop) {
  std::vector<BasicBlock*> outside_preds;
  for (auto* pred : loop.header->GetPredecessors()) {
    if (loop.blocks.count(pred) == 0U) {
      outside_preds.push_back(pred);
    }
  }
  if (outside_preds.size() != 1) {
    return false;
  }

  auto* preheader = outside_preds.front();
  auto* br = dynamic_cast<BranchInst*>(preheader->GetTerminator());
  if (!br || br->GetDest() != loop.header) {
    return false;
  }

  loop.preheader = preheader;
  return true;
}

std::vector<NaturalLoop> FindNaturalLoops(Function& func) {
  func.RebuildCFG();
  DominatorTree dom_tree(func);
  dom_tree.Rebuild();

  std::vector<NaturalLoop> loops;
  std::vector<std::pair<BasicBlock*, BasicBlock*>> seen_edges;
  for (const auto& block_ptr : func.GetBlocks()) {
    auto* latch = block_ptr.get();
    if (!latch) {
      continue;
    }
    for (auto* succ : latch->GetSuccessors()) {
      if (!succ || !dom_tree.Dominates(succ, latch)) {
        continue;
      }
      auto edge = std::make_pair(succ, latch);
      if (std::find(seen_edges.begin(), seen_edges.end(), edge) !=
          seen_edges.end()) {
        continue;
      }
      seen_edges.push_back(edge);

      auto loop = BuildNaturalLoop(succ, latch);
      if (SelectPreheader(loop)) {
        loops.push_back(std::move(loop));
      }
    }
  }

  std::sort(loops.begin(), loops.end(),
            [](const NaturalLoop& lhs, const NaturalLoop& rhs) {
              return lhs.blocks.size() < rhs.blocks.size();
            });
  return loops;
}

Instruction* FindHoistCandidate(Function& func, const NaturalLoop& loop) {
  for (const auto& block_ptr : func.GetBlocks()) {
    auto* block = block_ptr.get();
    if (!block || loop.blocks.count(block) == 0U) {
      continue;
    }
    for (const auto& inst : block->GetInstructions()) {
      if (!inst || !IsHoistableInstruction(*inst)) {
        continue;
      }
      if (HasLoopInvariantOperands(*inst, loop)) {
        return inst.get();
      }
    }
  }
  return nullptr;
}

bool MoveToPreheader(Instruction* inst, BasicBlock* preheader) {
  auto* source = inst ? inst->GetParent() : nullptr;
  if (!source || !preheader || source == preheader) {
    return false;
  }

  auto& source_insts = source->GetInstructions();
  auto source_it = std::find_if(
      source_insts.begin(), source_insts.end(),
      [&](const std::unique_ptr<Instruction>& item) { return item.get() == inst; });
  if (source_it == source_insts.end()) {
    return false;
  }

  auto moved = std::move(*source_it);
  source_insts.erase(source_it);
  moved->SetParent(preheader);

  auto& preheader_insts = preheader->GetInstructions();
  auto insert_pos = preheader_insts.end();
  if (!preheader_insts.empty() && preheader_insts.back()->IsTerminator()) {
    insert_pos = std::prev(preheader_insts.end());
  }
  preheader_insts.insert(insert_pos, std::move(moved));
  return true;
}

bool HoistLoop(Function& func, const NaturalLoop& loop) {
  bool changed = false;
  while (auto* inst = FindHoistCandidate(func, loop)) {
    if (!MoveToPreheader(inst, loop.preheader)) {
      break;
    }
    changed = true;
  }
  return changed;
}

bool RunOnFunction(Function& func) {
  bool changed = false;
  bool local_changed = true;
  while (local_changed) {
    local_changed = false;
    auto loops = FindNaturalLoops(func);
    for (const auto& loop : loops) {
      if (HoistLoop(func, loop)) {
        local_changed = true;
        changed = true;
        func.RebuildCFG();
        break;
      }
    }
  }
  return changed;
}

}  // namespace

void RunLICM(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (func && !func->GetBlocks().empty()) {
      RunOnFunction(*func);
    }
  }
}

}  // namespace ir
