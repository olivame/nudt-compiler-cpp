// 常量传播（Constant Propagation）：
// - 沿 use-def 关系传播已知常量
// - 将可替换的 SSA 值改写为常量，暴露更多折叠机会
// - 常与 ConstFold、DCE、CFGSimplify 迭代配合使用

#include "ir/IR.h"

namespace ir {
namespace {

bool SameValue(Value* lhs, Value* rhs) {
  return lhs == rhs;
}

Value* TryPropagate(Instruction* inst) {
  auto* phi = dynamic_cast<PhiInst*>(inst);
  if (!phi || phi->GetNumIncoming() == 0) {
    return nullptr;
  }

  Value* candidate = phi->GetIncomingValue(0);
  for (size_t i = 1; i < phi->GetNumIncoming(); ++i) {
    if (!SameValue(candidate, phi->GetIncomingValue(i))) {
      return nullptr;
    }
  }
  return candidate;
}

}  // namespace

void RunConstProp(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (!func) continue;
    for (const auto& block : func->GetBlocks()) {
      if (!block) continue;
      for (const auto& inst : block->GetInstructions()) {
        if (!inst) continue;
        if (auto* replacement = TryPropagate(inst.get())) {
          inst->ReplaceAllUsesWith(replacement);
        }
      }
    }
  }
}

}  // namespace ir
