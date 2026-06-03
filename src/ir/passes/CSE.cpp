// 公共子表达式消除（CSE）：
// - 识别并复用重复计算的等价表达式
// - 典型放置在 ConstFold 之后、DCE 之前
// - 当前先实现基本块内、纯表达式级别的保守 CSE

#include "ir/IR.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ir {
namespace {

enum class PureState { Visiting, Pure, Impure };

bool IsCommutativeBinary(Opcode op) {
  return op == Opcode::Add || op == Opcode::Mul;
}

bool IsCommutativeCmp(CmpOp op) {
  return op == CmpOp::Eq || op == CmpOp::Ne;
}

bool IsSafeDivOrMod(const Instruction& inst) {
  if (inst.GetOpcode() != Opcode::Div && inst.GetOpcode() != Opcode::Mod) {
    return false;
  }
  auto* bin = dynamic_cast<const BinaryInst*>(&inst);
  if (!bin || !bin->GetType() || !bin->GetType()->IsInt32()) {
    return false;
  }
  auto* rhs = dynamic_cast<ConstantInt*>(bin->GetRhs());
  return rhs && rhs->GetValue() != 0;
}

bool IsSpeculatablePureFunction(
    Function& func, std::unordered_map<const Function*, PureState>& pure_cache);

bool IsSpeculatablePureCall(
    const CallInst& call,
    std::unordered_map<const Function*, PureState>& pure_cache) {
  if (!call.GetType() || call.GetType()->IsVoid() || !call.GetFunc()) {
    return false;
  }
  return IsSpeculatablePureFunction(*call.GetFunc(), pure_cache);
}

bool IsSpeculatablePureFunction(
    Function& func, std::unordered_map<const Function*, PureState>& pure_cache) {
  if (func.GetBlocks().empty()) {
    return false;
  }

  auto cache_it = pure_cache.find(&func);
  if (cache_it != pure_cache.end()) {
    return cache_it->second == PureState::Pure ||
           cache_it->second == PureState::Visiting;
  }

  pure_cache[&func] = PureState::Visiting;
  for (const auto& block : func.GetBlocks()) {
    if (!block) {
      continue;
    }
    for (const auto& inst_ptr : block->GetInstructions()) {
      auto* inst = inst_ptr.get();
      if (!inst) {
        continue;
      }
      switch (inst->GetOpcode()) {
        case Opcode::Add:
        case Opcode::Sub:
        case Opcode::Mul:
        case Opcode::Neg:
        case Opcode::Cmp:
        case Opcode::FCmp:
        case Opcode::Zext:
        case Opcode::Br:
        case Opcode::CondBr:
        case Opcode::GEP:
        case Opcode::SIToFP:
        case Opcode::FPToSI:
        case Opcode::Phi:
        case Opcode::Ret:
          break;
        case Opcode::Div:
        case Opcode::Mod:
          if (!IsSafeDivOrMod(*inst)) {
            pure_cache[&func] = PureState::Impure;
            return false;
          }
          break;
        case Opcode::Call:
          if (!IsSpeculatablePureCall(static_cast<const CallInst&>(*inst),
                                      pure_cache)) {
            pure_cache[&func] = PureState::Impure;
            return false;
          }
          break;
        default:
          pure_cache[&func] = PureState::Impure;
          return false;
      }
    }
  }

  pure_cache[&func] = PureState::Pure;
  return true;
}

bool IsCSECandidate(const Instruction& inst,
                    std::unordered_map<const Function*, PureState>& pure_cache) {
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
    case Opcode::Call:
      return IsSpeculatablePureCall(static_cast<const CallInst&>(inst),
                                    pure_cache);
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

  if (auto* call = dynamic_cast<const CallInst*>(&inst)) {
    std::string key =
        "call:" + std::to_string(reinterpret_cast<std::uintptr_t>(call->GetFunc()));
    for (auto* arg : call->GetArgs()) {
      key += ":" + std::to_string(reinterpret_cast<std::uintptr_t>(arg));
    }
    return key;
  }

  return {};
}

void RunCSEOnBlock(BasicBlock& block,
                   std::unordered_map<const Function*, PureState>& pure_cache) {
  std::unordered_map<std::string, Instruction*> available;
  std::vector<Instruction*> to_delete;
  for (const auto& inst : block.GetInstructions()) {
    if (!inst || !IsCSECandidate(*inst, pure_cache)) {
      continue;
    }
    auto key = KeyForInstruction(*inst);
    if (key.empty()) {
      continue;
    }
    auto it = available.find(key);
    if (it != available.end()) {
      inst->ReplaceAllUsesWith(it->second);
      to_delete.push_back(inst.get());
      continue;
    }
    available.emplace(std::move(key), inst.get());
  }

  for (auto* inst : to_delete) {
    block.EraseInstruction(inst);
  }
}

}  // namespace

void RunCSE(Module& module) {
  std::unordered_map<const Function*, PureState> pure_cache;
  for (const auto& func : module.GetFunctions()) {
    if (!func) continue;
    for (const auto& block : func->GetBlocks()) {
      if (block) {
        RunCSEOnBlock(*block, pure_cache);
      }
    }
  }
}

}  // namespace ir
