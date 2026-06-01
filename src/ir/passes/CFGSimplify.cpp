// CFG 简化：
// - 删除不可达块
// - 合并空跳转块
// - 简化常量条件分支
// - 折叠退化 PHI

#include "ir/IR.h"

#include <unordered_set>
#include <vector>

namespace ir {
namespace {

bool IsSimpleBranchOnlyBlock(BasicBlock& block) {
  const auto& insts = block.GetInstructions();
  return insts.size() == 1 && dynamic_cast<BranchInst*>(insts.front().get()) != nullptr;
}

bool FoldDegeneratePhis(BasicBlock& block) {
  bool changed = false;
  std::vector<Instruction*> to_delete;
  for (const auto& inst : block.GetInstructions()) {
    auto* phi = dynamic_cast<PhiInst*>(inst.get());
    if (!phi) {
      break;
    }
    if (phi->GetNumIncoming() == 0) {
      continue;
    }
    Value* candidate = phi->GetIncomingValue(0);
    bool all_same = true;
    for (size_t i = 1; i < phi->GetNumIncoming(); ++i) {
      if (phi->GetIncomingValue(i) != candidate) {
        all_same = false;
        break;
      }
    }
    if (phi->GetNumIncoming() == 1 || all_same) {
      phi->ReplaceAllUsesWith(candidate);
      to_delete.push_back(phi);
      changed = true;
    }
  }
  for (auto* inst : to_delete) {
    block.EraseInstruction(inst);
  }
  return changed;
}

bool SimplifyConstantBranches(Function& func) {
  bool changed = false;
  for (const auto& block_ptr : func.GetBlocks()) {
    auto* block = block_ptr.get();
    if (!block) continue;
    auto* cond_br = dynamic_cast<CondBranchInst*>(block->GetTerminator());
    if (!cond_br) {
      continue;
    }

    auto* cond = dynamic_cast<ConstantInt*>(cond_br->GetCond());
    if (!cond) {
      continue;
    }

    auto* dest = cond->GetValue() != 0 ? cond_br->GetTrueBlock() : cond_br->GetFalseBlock();
    auto* removed =
        cond->GetValue() != 0 ? cond_br->GetFalseBlock() : cond_br->GetTrueBlock();
    if (removed) {
      for (const auto& inst : removed->GetInstructions()) {
        auto* phi = dynamic_cast<PhiInst*>(inst.get());
        if (!phi) {
          break;
        }
        phi->RemoveIncomingBlock(block);
      }
    }
    block->EraseInstruction(cond_br);
    block->Append<BranchInst>(dest);
    changed = true;
  }
  return changed;
}

bool RemoveUnreachableBlocks(Function& func) {
  auto* entry = func.GetEntry();
  if (!entry) {
    return false;
  }

  std::unordered_set<BasicBlock*> reachable;
  std::vector<BasicBlock*> worklist{entry};
  reachable.insert(entry);

  while (!worklist.empty()) {
    auto* block = worklist.back();
    worklist.pop_back();
    for (auto* succ : block->GetSuccessors()) {
      if (succ && reachable.insert(succ).second) {
        worklist.push_back(succ);
      }
    }
  }

  std::vector<BasicBlock*> to_remove;
  for (const auto& block_ptr : func.GetBlocks()) {
    auto* block = block_ptr.get();
    if (block && reachable.count(block) == 0U) {
      to_remove.push_back(block);
    }
  }

  if (to_remove.empty()) {
    return false;
  }

  for (auto* dead : to_remove) {
    for (auto* succ : dead->GetSuccessors()) {
      if (!succ) continue;
      for (const auto& inst : succ->GetInstructions()) {
        auto* phi = dynamic_cast<PhiInst*>(inst.get());
        if (!phi) {
          break;
        }
        phi->RemoveIncomingBlock(dead);
      }
    }
  }

  for (auto* dead : to_remove) {
    func.EraseBlock(dead);
  }
  return true;
}

bool MergePassthroughBlocks(Function& func) {
  bool changed = false;
  std::vector<BasicBlock*> blocks;
  for (const auto& block_ptr : func.GetBlocks()) {
    if (block_ptr) {
      blocks.push_back(block_ptr.get());
    }
  }

  for (auto* block : blocks) {
    if (!block || block == func.GetEntry()) {
      continue;
    }
    if (!IsSimpleBranchOnlyBlock(*block) || block->GetPredecessors().size() != 1) {
      continue;
    }

    auto* pred = block->GetPredecessors().front();
    auto* pred_br = dynamic_cast<BranchInst*>(pred ? pred->GetTerminator() : nullptr);
    auto* br = dynamic_cast<BranchInst*>(block->GetTerminator());
    if (!pred_br || pred_br->GetDest() != block || !br) {
      continue;
    }

    auto* succ = br->GetDest();
    if (!succ || succ == block) {
      continue;
    }

    for (const auto& inst : succ->GetInstructions()) {
      auto* phi = dynamic_cast<PhiInst*>(inst.get());
      if (!phi) {
        break;
      }
      phi->ReplaceIncomingBlock(block, pred);
    }

    pred_br->SetOperand(0, succ);
    func.EraseBlock(block);
    changed = true;
  }

  return changed;
}

bool SimplifyFunction(Function& func) {
  bool changed = false;
  bool local_changed = true;
  while (local_changed) {
    local_changed = false;
    func.RebuildCFG();

    if (SimplifyConstantBranches(func)) {
      local_changed = true;
      changed = true;
      func.RebuildCFG();
    }

    if (RemoveUnreachableBlocks(func)) {
      local_changed = true;
      changed = true;
      func.RebuildCFG();
    }

    if (MergePassthroughBlocks(func)) {
      local_changed = true;
      changed = true;
      func.RebuildCFG();
    }

    for (const auto& block : func.GetBlocks()) {
      if (block && FoldDegeneratePhis(*block)) {
        local_changed = true;
        changed = true;
      }
    }
  }
  return changed;
}

}  // namespace

void RunCFGSimplify(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (func && !func->GetBlocks().empty()) {
      SimplifyFunction(*func);
    }
  }
}

}  // namespace ir
