// 常量传播（Constant Propagation）：
// - 基于 SSA/use-def 的迭代传播
// - 识别可求值指令并将其使用点改写为常量
// - 与 ConstFold/CFGSimplify/DCE 迭代配合

#include "ir/IR.h"

#include <unordered_map>
#include <vector>

namespace ir {
namespace {

using ConstMap = std::unordered_map<Value*, ConstantValue*>;

ConstantValue* Resolve(Value* value, const ConstMap& known) {
  if (!value) return nullptr;
  if (auto* constant = dynamic_cast<ConstantValue*>(value)) {
    return constant;
  }
  auto it = known.find(value);
  return it == known.end() ? nullptr : it->second;
}

ConstantValue* TryEvaluate(Instruction* inst, Context& ctx, const ConstMap& known) {
  if (!inst) return nullptr;

  if (auto* phi = dynamic_cast<PhiInst*>(inst)) {
    if (phi->GetNumIncoming() == 0) {
      return nullptr;
    }
    auto* candidate = Resolve(phi->GetIncomingValue(0), known);
    if (!candidate) {
      return nullptr;
    }
    for (size_t i = 1; i < phi->GetNumIncoming(); ++i) {
      if (Resolve(phi->GetIncomingValue(i), known) != candidate) {
        return nullptr;
      }
    }
    return candidate;
  }

  if (auto* bin = dynamic_cast<BinaryInst*>(inst)) {
    auto* lhs = Resolve(bin->GetLhs(), known);
    auto* rhs = Resolve(bin->GetRhs(), known);
    if (!lhs || !rhs) {
      return nullptr;
    }

    if (auto* lhs_i = dynamic_cast<ConstantInt*>(lhs)) {
      auto* rhs_i = dynamic_cast<ConstantInt*>(rhs);
      if (!rhs_i) return nullptr;
      switch (bin->GetOpcode()) {
        case Opcode::Add:
          return ctx.GetConstInt(lhs_i->GetValue() + rhs_i->GetValue());
        case Opcode::Sub:
          return ctx.GetConstInt(lhs_i->GetValue() - rhs_i->GetValue());
        case Opcode::Mul:
          return ctx.GetConstInt(lhs_i->GetValue() * rhs_i->GetValue());
        case Opcode::Div:
          return rhs_i->GetValue() != 0 ? static_cast<ConstantValue*>(
                                              ctx.GetConstInt(lhs_i->GetValue() / rhs_i->GetValue()))
                                        : nullptr;
        case Opcode::Mod:
          return rhs_i->GetValue() != 0 ? static_cast<ConstantValue*>(
                                              ctx.GetConstInt(lhs_i->GetValue() % rhs_i->GetValue()))
                                        : nullptr;
        default:
          return nullptr;
      }
    }

    if (auto* lhs_f = dynamic_cast<ConstantFloat*>(lhs)) {
      auto* rhs_f = dynamic_cast<ConstantFloat*>(rhs);
      if (!rhs_f) return nullptr;
      switch (bin->GetOpcode()) {
        case Opcode::Add:
          return ctx.GetConstFloat(lhs_f->GetValue() + rhs_f->GetValue());
        case Opcode::Sub:
          return ctx.GetConstFloat(lhs_f->GetValue() - rhs_f->GetValue());
        case Opcode::Mul:
          return ctx.GetConstFloat(lhs_f->GetValue() * rhs_f->GetValue());
        case Opcode::Div:
          return rhs_f->GetValue() != 0.0f
                     ? static_cast<ConstantValue*>(
                           ctx.GetConstFloat(lhs_f->GetValue() / rhs_f->GetValue()))
                     : nullptr;
        default:
          return nullptr;
      }
    }
    return nullptr;
  }

  if (auto* unary = dynamic_cast<UnaryInst*>(inst)) {
    auto* operand = Resolve(unary->GetUnaryOperand(), known);
    if (!operand || inst->GetOpcode() != Opcode::Neg) {
      return nullptr;
    }
    if (auto* ci = dynamic_cast<ConstantInt*>(operand)) {
      return ctx.GetConstInt(-ci->GetValue());
    }
    if (auto* cf = dynamic_cast<ConstantFloat*>(operand)) {
      return ctx.GetConstFloat(-cf->GetValue());
    }
    return nullptr;
  }

  if (auto* cmp = dynamic_cast<CmpInst*>(inst)) {
    auto* lhs = dynamic_cast<ConstantInt*>(Resolve(cmp->GetLhs(), known));
    auto* rhs = dynamic_cast<ConstantInt*>(Resolve(cmp->GetRhs(), known));
    if (!lhs || !rhs) {
      return nullptr;
    }
    bool result = false;
    switch (cmp->GetCmpOp()) {
      case CmpOp::Eq: result = lhs->GetValue() == rhs->GetValue(); break;
      case CmpOp::Ne: result = lhs->GetValue() != rhs->GetValue(); break;
      case CmpOp::Lt: result = lhs->GetValue() < rhs->GetValue(); break;
      case CmpOp::Gt: result = lhs->GetValue() > rhs->GetValue(); break;
      case CmpOp::Le: result = lhs->GetValue() <= rhs->GetValue(); break;
      case CmpOp::Ge: result = lhs->GetValue() >= rhs->GetValue(); break;
    }
    return ctx.GetConstInt1(result);
  }

  if (auto* cmp = dynamic_cast<FCmpInst*>(inst)) {
    auto* lhs = dynamic_cast<ConstantFloat*>(Resolve(cmp->GetLhs(), known));
    auto* rhs = dynamic_cast<ConstantFloat*>(Resolve(cmp->GetRhs(), known));
    if (!lhs || !rhs) {
      return nullptr;
    }
    bool result = false;
    switch (cmp->GetCmpOp()) {
      case CmpOp::Eq: result = lhs->GetValue() == rhs->GetValue(); break;
      case CmpOp::Ne: result = lhs->GetValue() != rhs->GetValue(); break;
      case CmpOp::Lt: result = lhs->GetValue() < rhs->GetValue(); break;
      case CmpOp::Gt: result = lhs->GetValue() > rhs->GetValue(); break;
      case CmpOp::Le: result = lhs->GetValue() <= rhs->GetValue(); break;
      case CmpOp::Ge: result = lhs->GetValue() >= rhs->GetValue(); break;
    }
    return ctx.GetConstInt1(result);
  }

  if (auto* zext = dynamic_cast<ZextInst*>(inst)) {
    auto* value = dynamic_cast<ConstantInt*>(Resolve(zext->GetValue(), known));
    if (!value || !value->GetType()->IsInt1()) {
      return nullptr;
    }
    return ctx.GetConstInt(value->GetValue() != 0 ? 1 : 0);
  }

  if (auto* conv = dynamic_cast<SIToFPInst*>(inst)) {
    auto* value = dynamic_cast<ConstantInt*>(Resolve(conv->GetOperand(0), known));
    return value ? static_cast<ConstantValue*>(ctx.GetConstFloat(static_cast<float>(value->GetValue())))
                 : nullptr;
  }

  if (auto* conv = dynamic_cast<FPToSIInst*>(inst)) {
    auto* value = dynamic_cast<ConstantFloat*>(Resolve(conv->GetOperand(0), known));
    return value ? static_cast<ConstantValue*>(ctx.GetConstInt(static_cast<int>(value->GetValue())))
                 : nullptr;
  }

  return nullptr;
}

}  // namespace

void RunConstProp(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (!func) continue;

    ConstMap known;
    std::vector<std::pair<Instruction*, ConstantValue*>> replacements;
    bool changed = true;
    while (changed) {
      changed = false;
      for (const auto& block : func->GetBlocks()) {
        if (!block) continue;
        for (const auto& inst : block->GetInstructions()) {
          if (!inst) continue;
          auto* value = TryEvaluate(inst.get(), module.GetContext(), known);
          if (!value) {
            continue;
          }
          auto [it, inserted] = known.emplace(inst.get(), value);
          if (inserted || it->second != value) {
            it->second = value;
            changed = true;
          }
        }
      }
    }

    for (const auto& block : func->GetBlocks()) {
      if (!block) continue;
      for (const auto& inst : block->GetInstructions()) {
        if (!inst) continue;
        auto it = known.find(inst.get());
        if (it != known.end()) {
          replacements.push_back({inst.get(), it->second});
        }
      }
    }

    for (const auto& [inst, constant] : replacements) {
      inst->ReplaceAllUsesWith(constant);
    }
  }
}

}  // namespace ir
