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
