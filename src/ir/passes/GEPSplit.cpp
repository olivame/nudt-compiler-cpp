#include "ir/IR.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <vector>

namespace ir {
namespace {

bool IsZeroConstant(Value* value) {
  auto* constant = dynamic_cast<ConstantInt*>(value);
  return constant && constant->GetValue() == 0;
}

std::shared_ptr<Type> GetGEPResultType(Value* ptr,
                                       const std::vector<Value*>& indices) {
  if (!ptr || !ptr->GetType() || !ptr->GetType()->IsPointer()) {
    return nullptr;
  }
  auto cur_ty = ptr->GetType()->GetPointedType();
  if (!cur_ty) {
    return nullptr;
  }
  for (size_t i = 1; i < indices.size(); ++i) {
    if (!cur_ty->IsArray()) {
      return nullptr;
    }
    cur_ty = cur_ty->GetElementType();
  }
  return Type::GetPointerType(cur_ty);
}

std::vector<std::vector<Value*>> BuildSplitGroups(
    const std::vector<Value*>& indices, ConstantInt* zero) {
  std::vector<std::vector<Value*>> groups;
  if (indices.size() < 2) {
    return groups;
  }

  size_t pos = 0;
  if (IsZeroConstant(indices[0])) {
    if (indices.size() <= 2) {
      return groups;
    }
    groups.push_back({indices[0], indices[1]});
    pos = 2;
  } else {
    groups.push_back({indices[0]});
    pos = 1;
  }

  for (; pos < indices.size(); ++pos) {
    groups.push_back({zero, indices[pos]});
  }

  if (groups.size() < 2) {
    groups.clear();
  }
  return groups;
}

bool SplitGEP(GEPInst& gep, Context& ctx) {
  auto* block = gep.GetParent();
  if (!block) {
    return false;
  }

  const auto indices = gep.GetIndices();
  auto groups = BuildSplitGroups(indices, ctx.GetConstInt(0));
  if (groups.empty()) {
    return false;
  }

  Value* current = gep.GetPtr();
  std::vector<std::unique_ptr<Instruction>> created;
  created.reserve(groups.size());

  for (size_t i = 0; i < groups.size(); ++i) {
    auto result_ty = GetGEPResultType(current, groups[i]);
    if (!result_ty) {
      return false;
    }
    const bool is_last = i + 1 == groups.size();
    std::string name = is_last ? gep.GetName() : ctx.NextTemp();
    auto inst = std::make_unique<GEPInst>(result_ty, current, groups[i], name);
    inst->SetParent(block);
    current = inst.get();
    created.push_back(std::move(inst));
  }

  auto& instructions = block->GetInstructions();
  auto insert_pos = std::find_if(
      instructions.begin(), instructions.end(),
      [&](const std::unique_ptr<Instruction>& item) { return item.get() == &gep; });
  if (insert_pos == instructions.end()) {
    return false;
  }

  auto* replacement = created.back().get();
  gep.ReplaceAllUsesWith(replacement);
  instructions.insert(insert_pos, std::make_move_iterator(created.begin()),
                      std::make_move_iterator(created.end()));
  block->EraseInstruction(&gep);
  return true;
}

bool SplitFunction(Function& func, Context& ctx) {
  bool changed = false;
  bool local_changed = true;
  while (local_changed) {
    local_changed = false;
    std::vector<GEPInst*> geps;
    for (const auto& block : func.GetBlocks()) {
      if (!block) {
        continue;
      }
      for (const auto& inst : block->GetInstructions()) {
        if (auto* gep = dynamic_cast<GEPInst*>(inst.get())) {
          geps.push_back(gep);
        }
      }
    }

    for (auto* gep : geps) {
      if (gep && SplitGEP(*gep, ctx)) {
        local_changed = true;
        changed = true;
      }
    }
  }
  return changed;
}

}  // namespace

void RunGEPSplit(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (func && !func->GetBlocks().empty()) {
      SplitFunction(*func, module.GetContext());
    }
  }
}

}  // namespace ir
