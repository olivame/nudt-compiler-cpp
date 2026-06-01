// CFG 简化：
// - 删除不可达块、合并空块、简化分支等
// - 改善 IR 结构，便于后续优化与后端生成

#include "ir/IR.h"

namespace ir {
namespace {

bool SimplifyBlock(BasicBlock& block) {
  auto* terminator = block.GetTerminator();
  auto* cond_br = dynamic_cast<CondBranchInst*>(terminator);
  if (!cond_br) {
    return false;
  }

  auto* cond = dynamic_cast<ConstantInt*>(cond_br->GetCond());
  if (!cond) {
    return false;
  }

  auto* dest = cond->GetValue() != 0 ? cond_br->GetTrueBlock() : cond_br->GetFalseBlock();
  auto* removed = cond->GetValue() != 0 ? cond_br->GetFalseBlock() : cond_br->GetTrueBlock();
  if (removed) {
    for (const auto& inst : removed->GetInstructions()) {
      auto* phi = dynamic_cast<PhiInst*>(inst.get());
      if (!phi) {
        break;
      }
      phi->RemoveIncomingBlock(&block);
    }
  }
  block.EraseInstruction(cond_br);
  block.Append<BranchInst>(dest);
  return true;
}

}  // namespace

void RunCFGSimplify(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (!func || func->GetBlocks().empty()) continue;
    bool changed = false;
    for (const auto& block : func->GetBlocks()) {
      if (block && SimplifyBlock(*block)) {
        changed = true;
      }
    }
    if (changed) {
      func->RebuildCFG();
    }
  }
}

}  // namespace ir
