// 死代码删除（DCE）：
// - 删除无用指令与无用基本块
// - 通常与 CFG 简化配合使用

#include "ir/IR.h"

#include <unordered_set>
#include <vector>

namespace ir {
namespace {

bool IsPromotableAlloca(AllocaInst* alloca) {
  if (!alloca || !alloca->GetType() || !alloca->GetType()->IsPointer()) {
    return false;
  }
  auto value_ty = alloca->GetType()->GetPointedType();
  if (!value_ty || (!value_ty->IsInt32() && !value_ty->IsFloat() &&
                    !value_ty->IsPointer())) {
    return false;
  }
  for (const auto& use : alloca->GetUses()) {
    auto* user = use.GetUser();
    if (auto* load = dynamic_cast<LoadInst*>(user)) {
      if (load->GetPtr() != alloca) return false;
      continue;
    }
    if (auto* store = dynamic_cast<StoreInst*>(user)) {
      if (store->GetPtr() != alloca) return false;
      continue;
    }
    return false;
  }
  return true;
}

bool IsTriviallyDead(Instruction* inst) {
  if (!inst) return false;

  switch (inst->GetOpcode()) {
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
    case Opcode::Phi:
    case Opcode::Load:
    case Opcode::GEP:
      return inst->GetUses().empty();
    case Opcode::Alloca:
      return inst->GetUses().empty();
    case Opcode::Store: {
      auto* store = static_cast<StoreInst*>(inst);
      auto* alloca = dynamic_cast<AllocaInst*>(store->GetPtr());
      return alloca && IsPromotableAlloca(alloca);
    }
    default:
      return false;
  }
}

bool IsLiveRoot(Instruction* inst) {
  if (!inst) return false;
  switch (inst->GetOpcode()) {
    case Opcode::Store:
    case Opcode::Ret:
    case Opcode::Br:
    case Opcode::CondBr:
    case Opcode::Call:
      return true;
    default:
      return false;
  }
}

bool IsSweepable(Instruction* inst) {
  if (!inst) return false;
  switch (inst->GetOpcode()) {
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
    case Opcode::Phi:
    case Opcode::Load:
    case Opcode::GEP:
    case Opcode::Alloca:
      return true;
    default:
      return false;
  }
}

bool HasCall(Function& func) {
  for (const auto& block : func.GetBlocks()) {
    if (!block) continue;
    for (const auto& inst : block->GetInstructions()) {
      if (inst && inst->GetOpcode() == Opcode::Call) {
        return true;
      }
    }
  }
  return false;
}

bool ReferencesGlobalValue(Function& func) {
  for (const auto& block : func.GetBlocks()) {
    if (!block) continue;
    for (const auto& inst : block->GetInstructions()) {
      if (!inst) continue;
      for (size_t i = 0; i < inst->GetNumOperands(); ++i) {
        if (dynamic_cast<GlobalValue*>(inst->GetOperand(i))) {
          return true;
        }
      }
    }
  }
  return false;
}

bool RunMarkSweepDCE(Function& func) {
  // The current backend can become slower on call-heavy functions when this
  // pass aggressively removes closed SSA components and changes allocation
  // shape. Keep it to leaf functions that do not directly touch globals, where
  // it targets dead phi cycles without disturbing call-site/global hot paths.
  if (HasCall(func) || ReferencesGlobalValue(func)) {
    return false;
  }

  std::unordered_set<Instruction*> live;
  std::vector<Instruction*> worklist;

  auto mark_value = [&](Value* value) {
    auto* inst = dynamic_cast<Instruction*>(value);
    if (inst && live.insert(inst).second) {
      worklist.push_back(inst);
    }
  };

  for (const auto& block : func.GetBlocks()) {
    if (!block) continue;
    for (const auto& inst : block->GetInstructions()) {
      if (!IsLiveRoot(inst.get())) continue;
      if (live.insert(inst.get()).second) {
        worklist.push_back(inst.get());
      }
    }
  }

  while (!worklist.empty()) {
    auto* inst = worklist.back();
    worklist.pop_back();
    for (size_t i = 0; i < inst->GetNumOperands(); ++i) {
      mark_value(inst->GetOperand(i));
    }
  }

  std::vector<Instruction*> to_delete;
  for (const auto& block : func.GetBlocks()) {
    if (!block) continue;
    for (const auto& inst : block->GetInstructions()) {
      if (IsSweepable(inst.get()) && live.count(inst.get()) == 0U) {
        to_delete.push_back(inst.get());
      }
    }
  }

  if (to_delete.empty()) {
    return false;
  }

  for (auto* inst : to_delete) {
    inst->DropAllOperands();
  }
  for (auto* inst : to_delete) {
    if (auto* parent = inst->GetParent()) {
      parent->EraseInstruction(inst);
    }
  }
  func.RebuildCFG();
  return true;
}

bool RunDCEOnFunction(Function& func) {
  bool changed = false;

  bool local_changed = true;
  while (local_changed) {
    local_changed = false;
    for (const auto& block : func.GetBlocks()) {
      if (!block) continue;
      std::vector<Instruction*> to_delete;
      for (const auto& inst : block->GetInstructions()) {
        if (IsTriviallyDead(inst.get())) {
          to_delete.push_back(inst.get());
        }
      }
      if (to_delete.empty()) {
        continue;
      }
      for (auto* inst : to_delete) {
        block->EraseInstruction(inst);
        local_changed = true;
        changed = true;
      }
    }
  }

  if (RunMarkSweepDCE(func)) {
    changed = true;
  }

  func.RebuildCFG();
  return changed;
}

}  // namespace

void RunDCE(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (func && !func->GetBlocks().empty()) {
      RunDCEOnFunction(*func);
    }
  }
}

}  // namespace ir
