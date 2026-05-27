// IR 常量折叠：
// - 折叠可判定的常量表达式
// - 简化常量控制流分支（按实现范围裁剪）

#include "ir/IR.h"

#include <cmath>

namespace ir {
namespace {

ConstantInt* FoldIntBinary(Context& ctx, Opcode op, int lhs, int rhs) {
  switch (op) {
    case Opcode::Add:
      return ctx.GetConstInt(lhs + rhs);
    case Opcode::Sub:
      return ctx.GetConstInt(lhs - rhs);
    case Opcode::Mul:
      return ctx.GetConstInt(lhs * rhs);
    case Opcode::Div:
      return rhs != 0 ? ctx.GetConstInt(lhs / rhs) : nullptr;
    case Opcode::Mod:
      return rhs != 0 ? ctx.GetConstInt(lhs % rhs) : nullptr;
    default:
      return nullptr;
  }
}

ConstantFloat* FoldFloatBinary(Context& ctx, Opcode op, float lhs, float rhs) {
  switch (op) {
    case Opcode::Add:
      return ctx.GetConstFloat(lhs + rhs);
    case Opcode::Sub:
      return ctx.GetConstFloat(lhs - rhs);
    case Opcode::Mul:
      return ctx.GetConstFloat(lhs * rhs);
    case Opcode::Div:
      return rhs != 0.0f ? ctx.GetConstFloat(lhs / rhs) : nullptr;
    default:
      return nullptr;
  }
}

ConstantInt* FoldCmp(Context& ctx, CmpOp op, int lhs, int rhs) {
  bool result = false;
  switch (op) {
    case CmpOp::Eq: result = lhs == rhs; break;
    case CmpOp::Ne: result = lhs != rhs; break;
    case CmpOp::Lt: result = lhs < rhs; break;
    case CmpOp::Gt: result = lhs > rhs; break;
    case CmpOp::Le: result = lhs <= rhs; break;
    case CmpOp::Ge: result = lhs >= rhs; break;
  }
  return ctx.GetConstInt1(result);
}

ConstantInt* FoldFCmp(Context& ctx, CmpOp op, float lhs, float rhs) {
  bool result = false;
  switch (op) {
    case CmpOp::Eq: result = lhs == rhs; break;
    case CmpOp::Ne: result = lhs != rhs; break;
    case CmpOp::Lt: result = lhs < rhs; break;
    case CmpOp::Gt: result = lhs > rhs; break;
    case CmpOp::Le: result = lhs <= rhs; break;
    case CmpOp::Ge: result = lhs >= rhs; break;
  }
  return ctx.GetConstInt1(result);
}

Value* TryFoldInstruction(Instruction* inst, Context& ctx) {
  if (!inst) return nullptr;

  if (auto* bin = dynamic_cast<BinaryInst*>(inst)) {
    if (auto* lhs_i = dynamic_cast<ConstantInt*>(bin->GetLhs())) {
      if (auto* rhs_i = dynamic_cast<ConstantInt*>(bin->GetRhs())) {
        return FoldIntBinary(ctx, bin->GetOpcode(), lhs_i->GetValue(), rhs_i->GetValue());
      }
    }
    if (auto* lhs_f = dynamic_cast<ConstantFloat*>(bin->GetLhs())) {
      if (auto* rhs_f = dynamic_cast<ConstantFloat*>(bin->GetRhs())) {
        return FoldFloatBinary(ctx, bin->GetOpcode(), lhs_f->GetValue(), rhs_f->GetValue());
      }
    }
    return nullptr;
  }

  if (auto* unary = dynamic_cast<UnaryInst*>(inst)) {
    if (inst->GetOpcode() == Opcode::Neg) {
      if (auto* operand_i = dynamic_cast<ConstantInt*>(unary->GetUnaryOperand())) {
        return ctx.GetConstInt(-operand_i->GetValue());
      }
      if (auto* operand_f = dynamic_cast<ConstantFloat*>(unary->GetUnaryOperand())) {
        return ctx.GetConstFloat(-operand_f->GetValue());
      }
    }
    return nullptr;
  }

  if (auto* cmp = dynamic_cast<CmpInst*>(inst)) {
    auto* lhs = dynamic_cast<ConstantInt*>(cmp->GetLhs());
    auto* rhs = dynamic_cast<ConstantInt*>(cmp->GetRhs());
    return (lhs && rhs) ? static_cast<Value*>(FoldCmp(ctx, cmp->GetCmpOp(),
                                                      lhs->GetValue(), rhs->GetValue()))
                        : nullptr;
  }

  if (auto* cmp = dynamic_cast<FCmpInst*>(inst)) {
    auto* lhs = dynamic_cast<ConstantFloat*>(cmp->GetLhs());
    auto* rhs = dynamic_cast<ConstantFloat*>(cmp->GetRhs());
    return (lhs && rhs) ? static_cast<Value*>(FoldFCmp(ctx, cmp->GetCmpOp(),
                                                       lhs->GetValue(), rhs->GetValue()))
                        : nullptr;
  }

  if (auto* zext = dynamic_cast<ZextInst*>(inst)) {
    if (auto* value = dynamic_cast<ConstantInt*>(zext->GetValue())) {
      if (!value->GetType()->IsInt1()) {
        return nullptr;
      }
      return ctx.GetConstInt(value->GetValue() != 0 ? 1 : 0);
    }
    return nullptr;
  }

  if (auto* conv = dynamic_cast<SIToFPInst*>(inst)) {
    if (auto* value = dynamic_cast<ConstantInt*>(conv->GetOperand(0))) {
      return ctx.GetConstFloat(static_cast<float>(value->GetValue()));
    }
    return nullptr;
  }

  if (auto* conv = dynamic_cast<FPToSIInst*>(inst)) {
    if (auto* value = dynamic_cast<ConstantFloat*>(conv->GetOperand(0))) {
      return ctx.GetConstInt(static_cast<int>(value->GetValue()));
    }
    return nullptr;
  }

  return nullptr;
}

}  // namespace

void RunConstFold(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (!func) continue;
    for (const auto& block : func->GetBlocks()) {
      if (!block) continue;
      for (const auto& inst : block->GetInstructions()) {
        if (!inst) continue;
        if (auto* folded = TryFoldInstruction(inst.get(), module.GetContext())) {
          inst->ReplaceAllUsesWith(folded);
        }
      }
    }
  }
}

}  // namespace ir
