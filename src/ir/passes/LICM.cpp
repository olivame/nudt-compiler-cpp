#include "ir/IR.h"

#include <algorithm>
#include <memory>
#include <unordered_map>

namespace ir {
namespace {

enum class PureState { Visiting, Pure, Impure };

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

bool IsRowBaseGEP(const GEPInst& gep) {
  auto* ptr = gep.GetPtr();
  if (!ptr || !ptr->GetType() || !ptr->GetType()->IsPointer()) {
    return false;
  }
  auto pointed = ptr->GetType()->GetPointedType();
  if (!pointed || !pointed->IsArray()) {
    return false;
  }

  const auto indices = gep.GetIndices();
  if (indices.size() == 1) {
    return true;
  }

  if (indices.size() == 2) {
    auto* first = dynamic_cast<ConstantInt*>(indices[0]);
    return first && first->GetValue() == 0 && pointed->GetElementType() &&
           pointed->GetElementType()->IsArray();
  }
  return false;
}

bool IsDefinedInLoop(Value* value, const LoopInfo::Loop& loop) {
  auto* inst = dynamic_cast<Instruction*>(value);
  return inst && inst->GetParent() &&
         loop.GetBlocks().count(inst->GetParent()) != 0U;
}

int CountLoopInstructions(const LoopInfo::Loop& loop) {
  int count = 0;
  for (auto* block : loop.GetBlocks()) {
    if (block) {
      count += static_cast<int>(block->GetInstructions().size());
    }
  }
  return count;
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

bool IsDirectStableMemoryObject(Value* ptr) {
  if (!ptr || !ptr->GetType() || !ptr->GetType()->IsPointer()) {
    return false;
  }

  auto pointed = ptr->GetType()->GetPointedType();
  if (!pointed || (!pointed->IsInt32() && !pointed->IsFloat())) {
    return false;
  }

  return dynamic_cast<GlobalVariable*>(ptr) != nullptr ||
         dynamic_cast<AllocaInst*>(ptr) != nullptr;
}

bool IsSameMemoryObject(Value* lhs, Value* rhs) {
  return lhs && rhs && lhs == rhs;
}

bool LoopMayClobberPtr(
    const LoopInfo::Loop& loop, Value* ptr,
    std::unordered_map<const Function*, PureState>& pure_cache) {
  for (auto* block : loop.GetBlocks()) {
    if (!block) {
      continue;
    }
    for (const auto& inst_ptr : block->GetInstructions()) {
      auto* inst = inst_ptr.get();
      if (!inst) {
        continue;
      }
      if (auto* call = dynamic_cast<CallInst*>(inst)) {
        if (!IsSpeculatablePureCall(*call, pure_cache)) {
          return true;
        }
      }
      auto* store = dynamic_cast<StoreInst*>(inst);
      if (store && IsSameMemoryObject(store->GetPtr(), ptr)) {
        return true;
      }
    }
  }
  return false;
}

bool LoopHasSpeculatablePureCall(
    const LoopInfo::Loop& loop,
    std::unordered_map<const Function*, PureState>& pure_cache) {
  for (auto* block : loop.GetBlocks()) {
    if (!block) {
      continue;
    }
    for (const auto& inst_ptr : block->GetInstructions()) {
      auto* call = dynamic_cast<CallInst*>(inst_ptr.get());
      if (call && IsSpeculatablePureCall(*call, pure_cache)) {
        return true;
      }
    }
  }
  return false;
}

bool CanHoistLoad(const LoadInst& load, const LoopInfo::Loop& loop,
                  std::unordered_map<const Function*, PureState>& pure_cache) {
  constexpr int kMaxLoadHoistLoopInstructions = 20;
  auto* ptr = load.GetPtr();
  return CountLoopInstructions(loop) <= kMaxLoadHoistLoopInstructions &&
         LoopHasSpeculatablePureCall(loop, pure_cache) &&
         IsDirectStableMemoryObject(ptr) && !IsDefinedInLoop(ptr, loop) &&
         !LoopMayClobberPtr(loop, ptr, pure_cache);
}

bool IsHoistableInstruction(const Instruction& inst,
                            const LoopInfo::Loop& loop,
                            std::unordered_map<const Function*, PureState>&
                                pure_cache) {
  switch (inst.GetOpcode()) {
    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::Mul:
    case Opcode::Neg:
    case Opcode::Cmp:
    case Opcode::FCmp:
    case Opcode::Zext:
    case Opcode::SIToFP:
    case Opcode::FPToSI:
      return true;
    case Opcode::GEP:
      return IsRowBaseGEP(static_cast<const GEPInst&>(inst));
    case Opcode::Load:
      return CanHoistLoad(static_cast<const LoadInst&>(inst), loop, pure_cache);
    case Opcode::Call:
      return IsSpeculatablePureCall(static_cast<const CallInst&>(inst),
                                    pure_cache);
    case Opcode::Div:
    case Opcode::Mod:
      return IsSafeDivOrMod(inst);
    default:
      return false;
  }
}

bool HasLoopInvariantOperands(const Instruction& inst,
                              const LoopInfo::Loop& loop) {
  for (size_t i = 0; i < inst.GetNumOperands(); ++i) {
    if (IsDefinedInLoop(inst.GetOperand(i), loop)) {
      return false;
    }
  }
  return true;
}

Instruction* FindHoistCandidate(
    Function& func, const LoopInfo::Loop& loop,
    std::unordered_map<const Function*, PureState>& pure_cache) {
  for (const auto& block_ptr : func.GetBlocks()) {
    auto* block = block_ptr.get();
    if (!block || loop.GetBlocks().count(block) == 0U) {
      continue;
    }
    for (const auto& inst : block->GetInstructions()) {
      if (!inst || !IsHoistableInstruction(*inst, loop, pure_cache)) {
        continue;
      }
      if (HasLoopInvariantOperands(*inst, loop)) {
        return inst.get();
      }
    }
  }
  return nullptr;
}

bool MoveToPreheader(Instruction* inst, BasicBlock* preheader) {
  auto* source = inst ? inst->GetParent() : nullptr;
  if (!source || !preheader || source == preheader) {
    return false;
  }

  auto& source_insts = source->GetInstructions();
  auto source_it = std::find_if(
      source_insts.begin(), source_insts.end(),
      [&](const std::unique_ptr<Instruction>& item) { return item.get() == inst; });
  if (source_it == source_insts.end()) {
    return false;
  }

  auto moved = std::move(*source_it);
  source_insts.erase(source_it);
  moved->SetParent(preheader);

  auto& preheader_insts = preheader->GetInstructions();
  auto insert_pos = preheader_insts.end();
  if (!preheader_insts.empty() && preheader_insts.back()->IsTerminator()) {
    insert_pos = std::prev(preheader_insts.end());
  }
  preheader_insts.insert(insert_pos, std::move(moved));
  return true;
}

bool HoistLoop(Function& func, const LoopInfo::Loop& loop,
               std::unordered_map<const Function*, PureState>& pure_cache) {
  auto* preheader = loop.GetPreheader();
  if (!preheader) {
    return false;
  }

  bool changed = false;
  while (auto* inst = FindHoistCandidate(func, loop, pure_cache)) {
    if (!MoveToPreheader(inst, preheader)) {
      break;
    }
    changed = true;
  }
  return changed;
}

bool RunOnFunction(Function& func,
                   std::unordered_map<const Function*, PureState>& pure_cache) {
  bool changed = false;
  bool local_changed = true;
  while (local_changed) {
    local_changed = false;
    LoopInfo loop_info(func);
    loop_info.Rebuild();
    for (const auto& loop : loop_info.GetLoops()) {
      if (HoistLoop(func, loop, pure_cache)) {
        local_changed = true;
        changed = true;
        func.RebuildCFG();
        break;
      }
    }
  }
  return changed;
}

}  // namespace

void RunLICM(Module& module) {
  std::unordered_map<const Function*, PureState> pure_cache;
  for (const auto& func : module.GetFunctions()) {
    if (func && !func->GetBlocks().empty()) {
      RunOnFunction(*func, pure_cache);
    }
  }
}

}  // namespace ir
