// 公共子表达式消除（CSE）：
// - 识别并复用重复计算的等价表达式
// - 典型放置在 ConstFold 之后、DCE 之前
// - 当前先实现基本块内、纯表达式级别的保守 CSE

#include "ir/IR.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace ir {
namespace {

bool IsCommutativeBinary(Opcode op) {
  return op == Opcode::Add || op == Opcode::Mul;
}

bool IsCommutativeCmp(CmpOp op) {
  return op == CmpOp::Eq || op == CmpOp::Ne;
}

bool IsCSECandidate(const Instruction& inst) {
  switch (inst.GetOpcode()) {
    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::Mul:
    case Opcode::Div:
    case Opcode::Mod:
    case Opcode::Neg:
    case Opcode::Cmp:
    case Opcode::FCmp:
    case Opcode::Zext:
    case Opcode::SIToFP:
    case Opcode::FPToSI:
    case Opcode::GEP:
      return true;
    default:
      return false;
  }
}

std::pair<Value*, Value*> NormalizePair(Value* lhs, Value* rhs) {
  auto lhs_key = reinterpret_cast<std::uintptr_t>(lhs);
  auto rhs_key = reinterpret_cast<std::uintptr_t>(rhs);
  return lhs_key <= rhs_key ? std::make_pair(lhs, rhs) : std::make_pair(rhs, lhs);
}

std::string KeyForInstruction(const Instruction& inst) {
  if (auto* bin = dynamic_cast<const BinaryInst*>(&inst)) {
    Value* lhs = bin->GetLhs();
    Value* rhs = bin->GetRhs();
    if (IsCommutativeBinary(bin->GetOpcode())) {
      auto norm = NormalizePair(lhs, rhs);
      lhs = norm.first;
      rhs = norm.second;
    }
    return "bin:" + std::to_string(static_cast<int>(bin->GetOpcode())) + ":" +
           std::to_string(reinterpret_cast<std::uintptr_t>(lhs)) + ":" +
           std::to_string(reinterpret_cast<std::uintptr_t>(rhs));
  }

  if (auto* unary = dynamic_cast<const UnaryInst*>(&inst)) {
    return "un:" + std::to_string(static_cast<int>(unary->GetOpcode())) + ":" +
           std::to_string(reinterpret_cast<std::uintptr_t>(unary->GetUnaryOperand()));
  }

  if (auto* cmp = dynamic_cast<const CmpInst*>(&inst)) {
    Value* lhs = cmp->GetLhs();
    Value* rhs = cmp->GetRhs();
    if (IsCommutativeCmp(cmp->GetCmpOp())) {
      auto norm = NormalizePair(lhs, rhs);
      lhs = norm.first;
      rhs = norm.second;
    }
    return "icmp:" + std::to_string(static_cast<int>(cmp->GetCmpOp())) + ":" +
           std::to_string(reinterpret_cast<std::uintptr_t>(lhs)) + ":" +
           std::to_string(reinterpret_cast<std::uintptr_t>(rhs));
  }

  if (auto* cmp = dynamic_cast<const FCmpInst*>(&inst)) {
    Value* lhs = cmp->GetLhs();
    Value* rhs = cmp->GetRhs();
    if (IsCommutativeCmp(cmp->GetCmpOp())) {
      auto norm = NormalizePair(lhs, rhs);
      lhs = norm.first;
      rhs = norm.second;
    }
    return "fcmp:" + std::to_string(static_cast<int>(cmp->GetCmpOp())) + ":" +
           std::to_string(reinterpret_cast<std::uintptr_t>(lhs)) + ":" +
           std::to_string(reinterpret_cast<std::uintptr_t>(rhs));
  }

  if (auto* zext = dynamic_cast<const ZextInst*>(&inst)) {
    return "zext:" + std::to_string(reinterpret_cast<std::uintptr_t>(zext->GetValue()));
  }

  if (auto* conv = dynamic_cast<const SIToFPInst*>(&inst)) {
    return "sitofp:" +
           std::to_string(reinterpret_cast<std::uintptr_t>(conv->GetOperand(0)));
  }

  if (auto* conv = dynamic_cast<const FPToSIInst*>(&inst)) {
    return "fptosi:" +
           std::to_string(reinterpret_cast<std::uintptr_t>(conv->GetOperand(0)));
  }

  if (auto* gep = dynamic_cast<const GEPInst*>(&inst)) {
    std::string key =
        "gep:" + std::to_string(reinterpret_cast<std::uintptr_t>(gep->GetPtr()));
    for (auto* index : gep->GetIndices()) {
      key += ":" + std::to_string(reinterpret_cast<std::uintptr_t>(index));
    }
    return key;
  }

  return {};
}

void RunCSEOnBlock(BasicBlock& block) {
  std::unordered_map<std::string, Instruction*> available;
  for (const auto& inst : block.GetInstructions()) {
    if (!inst || !IsCSECandidate(*inst)) {
      continue;
    }
    auto key = KeyForInstruction(*inst);
    if (key.empty()) {
      continue;
    }
    auto it = available.find(key);
    if (it != available.end()) {
      inst->ReplaceAllUsesWith(it->second);
      continue;
    }
    available.emplace(std::move(key), inst.get());
  }
}

}  // namespace

void RunCSE(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (!func) continue;
    for (const auto& block : func->GetBlocks()) {
      if (block) {
        RunCSEOnBlock(*block);
      }
    }
  }
}

}  // namespace ir
