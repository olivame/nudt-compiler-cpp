#include "irgen/IRGen.h"

#include <stdexcept>

#include "SysYParser.h"
#include "ir/IR.h"
#include "utils/Log.h"

std::any IRGenImpl::visitBlock(SysYParser::BlockContext* ctx) {
  if (!ctx) {
    throw std::runtime_error(FormatError("irgen", "缺少语句块"));
  }
  bool terminated = false;
  for (auto* item : ctx->blockItem()) {
    if (item) {
      if (VisitBlockItemResult(*item) == BlockFlow::Terminated) {
        terminated = true;
        break;
      }
    }
  }
  return terminated ? BlockFlow::Terminated : BlockFlow::Continue;
}

IRGenImpl::BlockFlow IRGenImpl::VisitBlockItemResult(
    SysYParser::BlockItemContext& item) {
  return std::any_cast<BlockFlow>(item.accept(this));
}

std::any IRGenImpl::visitBlockItem(SysYParser::BlockItemContext* ctx) {
  if (!ctx) {
    throw std::runtime_error(FormatError("irgen", "缺少块内项"));
  }
  if (ctx->decl()) {
    ctx->decl()->accept(this);
    return BlockFlow::Continue;
  }
  if (ctx->stmt()) {
    return ctx->stmt()->accept(this);
  }
  throw std::runtime_error(FormatError("irgen", "暂不支持的语句或声明"));
}

// 变量声明的 IR 生成目前也是最小实现：
// - 先检查声明的基础类型，当前仅支持局部 int；
// - 再把 Decl 中的变量定义交给 visitVarDef 继续处理。
//
// 和更完整的版本相比，这里还没有：
// - 一个 Decl 中多个变量定义的顺序处理；
// - const、数组、全局变量等不同声明形态；
// - 更丰富的类型系统。
std::any IRGenImpl::visitDecl(SysYParser::DeclContext* ctx) {
  if (!ctx) {
    throw std::runtime_error(FormatError("irgen", "缺少变量声明"));
  }
  // 当前语法中 decl 包含 constDecl 或 varDecl，这里只支持 varDecl
  auto* var_decl = ctx->varDecl();
  if (!var_decl) {
    throw std::runtime_error(FormatError("irgen", "当前仅支持变量声明"));
  }
  if (!var_decl->bType() || !var_decl->bType()->INT()) {
    throw std::runtime_error(FormatError("irgen", "当前仅支持局部 int 变量声明"));
  }
  // 遍历所有 varDef
  for (auto* var_def : var_decl->varDef()) {
    if (var_def) {
      var_def->accept(this);
    }
  }
  return BlockFlow::Continue;
}


// 当前仍是教学用的最小版本，因此这里只支持：
// - 局部 int 变量；
// - 标量初始化；
// - 一个 VarDef 对应一个槽位。
std::any IRGenImpl::visitVarDef(SysYParser::VarDefContext* ctx) {
  if (!ctx) {
    throw std::runtime_error(FormatError("irgen", "缺少变量定义"));
  }
  if (!ctx->ID()) {
    throw std::runtime_error(FormatError("irgen", "变量声明缺少名称"));
  }
  // 暂不支持数组声明（constIndex）
  if (!ctx->constIndex().empty()) {
    throw std::runtime_error(FormatError("irgen", "暂不支持数组声明"));
  }
  std::string var_name = ctx->ID()->getText();
  if (storage_map_.find(var_name) != storage_map_.end()) {
    throw std::runtime_error(FormatError("irgen", "声明重复生成存储槽位"));
  }
  auto* slot = builder_.CreateAllocaI32(module_.GetContext().NextTemp());
  storage_map_[var_name] = slot;

  ir::Value* init = nullptr;
  if (auto* init_val = ctx->initVal()) {
    if (!init_val->exp()) {
      throw std::runtime_error(FormatError("irgen", "当前不支持聚合初始化"));
    }
    init = EvalExpr(*init_val->exp());
  } else {
    init = builder_.CreateConstInt(0);
  }
  builder_.CreateStore(init, slot);
  return BlockFlow::Continue;
}
