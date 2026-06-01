#include "ir/IR.h"

#include <algorithm>
#include <memory>

namespace ir {
namespace {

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

bool IsDefinedInLoop(Value* value, const LoopInfo::Loop& loop) {
  auto* inst = dynamic_cast<Instruction*>(value);
  return inst && inst->GetParent() &&
         loop.GetBlocks().count(inst->GetParent()) != 0U;
}

bool HasLoopInvariantOperands(const Instruction& inst,
                              const LoopInfo::Loop& loop) {
  for (size_t i = 0; i < inst.GetNumOperands(); ++i) {
    if (IsDefinedInLoop(inst.GetOperand(i), loop)) {
      return false;
    }
  }
  return true;
}

Instruction* FindHoistCandidate(Function& func, const LoopInfo::Loop& loop) {
  for (const auto& block_ptr : func.GetBlocks()) {
    auto* block = block_ptr.get();
    if (!block || loop.GetBlocks().count(block) == 0U) {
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

bool HoistLoop(Function& func, const LoopInfo::Loop& loop) {
  auto* preheader = loop.GetPreheader();
  if (!preheader) {
    return false;
  }

  bool changed = false;
  while (auto* inst = FindHoistCandidate(func, loop)) {
    if (!MoveToPreheader(inst, preheader)) {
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
    LoopInfo loop_info(func);
    loop_info.Rebuild();
    for (const auto& loop : loop_info.GetLoops()) {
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
