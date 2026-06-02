// IR Pass 管理骨架。

#include "ir/IR.h"

#include <sstream>

namespace ir {
namespace {

std::string DumpModule(const Module& module) {
  std::ostringstream oss;
  IRPrinter printer;
  printer.Print(module, oss);
  return oss.str();
}

}  // namespace

void RunDefaultIRPasses(Module& module, bool enable_mem2reg) {
  constexpr int kMaxIterations = 8;

  auto rebuild_cfg = [&]() {
    for (const auto& func : module.GetFunctions()) {
      if (func) {
        func->RebuildCFG();
      }
    }
  };

  rebuild_cfg();
  if (!enable_mem2reg) {
    return;
  }

  std::string before = DumpModule(module);
  for (int iter = 0; iter < kMaxIterations; ++iter) {
    RunMem2Reg(module);
    RunConstFold(module);
    RunCFGSimplify(module);
    RunSimpleInline(module);
    RunGEPSplit(module);
    RunConstProp(module);
    RunConstFold(module);
    RunCSE(module);
    RunLICM(module);
    RunLocalMemOpt(module);
    RunCSE(module);
    RunDCE(module);
    RunCFGSimplify(module);
    RunConstFold(module);
    rebuild_cfg();

    std::string after = DumpModule(module);
    if (after == before) {
      break;
    }
    before = std::move(after);
  }

  RunArrayReductionFold(module);
  rebuild_cfg();
}

}  // namespace ir
