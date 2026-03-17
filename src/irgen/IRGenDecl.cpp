#include "irgen/IRGen.h"

#include <stdexcept>

#include "SysYParser.h"
#include "ir/IR.h"
#include "utils/Log.h"

namespace {

std::string GetLValueName(SysYParser::LValueContext& lvalue) {
  if (!lvalue.ID()) {
    throw std::runtime_error(FormatError("irgen", "非法左值"));
  }
  return lvalue.ID()->getText();
}

}  // namespace

void IRGenImpl::GenBlock(SysYParser::BlockStmtContext& block) {
  for (auto* item : block.blockItem()) {
    if (item) {
      if (GenBlockItem(*item)) {
        // 当前语法要求 return 为块内最后一条语句；命中后可停止生成。
        break;
      }
    }
  }
}

bool IRGenImpl::GenBlockItem(SysYParser::BlockItemContext& item) {
  if (item.decl()) {
    GenDecl(*item.decl());
    return false;
  }
  if (item.stmt()) {
    return GenStmt(*item.stmt());
  }
  throw std::runtime_error(FormatError("irgen", "暂不支持的语句或声明"));
}

void IRGenImpl::GenDecl(SysYParser::DeclContext& decl) {
  if (!decl.btype() || !decl.btype()->INT()) {
    throw std::runtime_error(FormatError("irgen", "当前仅支持局部 int 变量声明"));
  }
  auto* var_def = decl.varDef();
  if (!var_def) {
    throw std::runtime_error(FormatError("irgen", "非法变量声明"));
  }
  GenVarDef(*var_def);
}

void IRGenImpl::GenVarDef(SysYParser::VarDefContext& decl) {
  if (!decl.lValue()) {
    throw std::runtime_error(FormatError("irgen", "变量声明缺少名称"));
  }
  GetLValueName(*decl.lValue());
  if (storage_map_.find(&decl) != storage_map_.end()) {
    throw std::runtime_error(FormatError("irgen", "声明重复生成存储槽位"));
  }
  auto* slot = builder_.CreateAllocaI32(module_.GetContext().NextTemp());
  storage_map_[&decl] = slot;

  ir::Value* init = nullptr;
  if (auto* init_value = decl.initValue()) {
    if (!init_value->exp()) {
      throw std::runtime_error(FormatError("irgen", "当前不支持聚合初始化"));
    }
    init = GenExpr(*init_value->exp());
  } else {
    init = builder_.CreateConstInt(0);
  }
  builder_.CreateStore(init, slot);
}
