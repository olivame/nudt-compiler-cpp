// IR Pass 管理骨架。

#include "ir/IR.h"

namespace ir {

void RunDefaultIRPasses(Module& module, bool enable_mem2reg) {
  for (const auto& func : module.GetFunctions()) {
    if (func) {
      func->RebuildCFG();
    }
  }
  if (enable_mem2reg) {
    RunMem2Reg(module);
    RunConstFold(module);
    RunCFGSimplify(module);
    RunConstProp(module);
    RunCSE(module);
    RunDCE(module);
    RunConstFold(module);
  }
}

}  // namespace ir
