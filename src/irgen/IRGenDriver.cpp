#include "irgen/IRGen.h"

#include <memory>

#include "SysYParser.h"
#include "ir/IR.h"
#include "utils/Log.h"

std::unique_ptr<ir::Module> GenerateIR(SysYParser::CompUnitContext& tree,
                                       const SemanticContext& sema) {
  auto module = std::make_unique<ir::Module>();
  IRGenImpl gen(*module, sema);
  tree.accept(&gen);
  return module;
}
