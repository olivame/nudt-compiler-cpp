// Mem2Reg（SSA 构造）：
// - 将局部变量的 alloca/load/store 提升为 SSA 形式
// - 插入 PHI 并重写使用，依赖支配树等分析

#include "ir/IR.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "utils/Log.h"

namespace ir {
namespace {

using PhiMap = std::unordered_map<AllocaInst*, std::unordered_map<BasicBlock*, PhiInst*>>;
using RenameStack = std::unordered_map<AllocaInst*, std::vector<Value*>>;

bool IsPromotableType(const Type& ty) {
  return ty.IsInt32() || ty.IsFloat() || ty.IsPointer();
}

bool IsPromotableAlloca(AllocaInst* alloca) {
  if (!alloca || !alloca->GetType() || !alloca->GetType()->IsPointer()) {
    return false;
  }
  auto value_ty = alloca->GetType()->GetPointedType();
  if (!value_ty || !IsPromotableType(*value_ty)) {
    return false;
  }
  for (const auto& use : alloca->GetUses()) {
    auto* user = use.GetUser();
    if (auto* load = dynamic_cast<LoadInst*>(user)) {
      if (load->GetPtr() != alloca) {
        return false;
      }
      continue;
    }
    if (auto* store = dynamic_cast<StoreInst*>(user)) {
      if (store->GetPtr() != alloca) {
        return false;
      }
      continue;
    }
    return false;
  }
  return true;
}

Value* GetFallbackValue(AllocaInst* alloca, Context& ctx) {
  auto value_ty = alloca->GetType()->GetPointedType();
  if (!value_ty) {
    throw std::runtime_error(FormatError("mem2reg", "alloca 缺少 pointed type"));
  }
  if (value_ty->IsInt32()) {
    return ctx.GetConstInt(0);
  }
  if (value_ty->IsFloat()) {
    return ctx.GetConstFloat(0.0f);
  }
  throw std::runtime_error(
      FormatError("mem2reg", "检测到未初始化的 pointer 变量读取，当前不支持默认值构造"));
}

void CollectPromotableAllocas(Function& func, std::vector<AllocaInst*>& allocas) {
  for (const auto& block : func.GetBlocks()) {
    if (!block) continue;
    for (const auto& inst : block->GetInstructions()) {
      auto* alloca = dynamic_cast<AllocaInst*>(inst.get());
      if (alloca && IsPromotableAlloca(alloca)) {
        allocas.push_back(alloca);
      }
    }
  }
}

void InsertPhiNodes(Context& ctx, DominatorTree& dom_tree,
                    const std::vector<AllocaInst*>& allocas, PhiMap& phi_map) {
  for (auto* alloca : allocas) {
    std::unordered_set<BasicBlock*> def_blocks;
    std::vector<BasicBlock*> worklist;
    for (const auto& use : alloca->GetUses()) {
      auto* store = dynamic_cast<StoreInst*>(use.GetUser());
      if (!store || store->GetPtr() != alloca) {
        continue;
      }
      auto* parent = store->GetParent();
      if (parent && def_blocks.insert(parent).second) {
        worklist.push_back(parent);
      }
    }

    std::unordered_set<BasicBlock*> has_phi;
    for (size_t i = 0; i < worklist.size(); ++i) {
      auto* block = worklist[i];
      for (auto* frontier : dom_tree.GetDominanceFrontier(block)) {
        if (!frontier || has_phi.count(frontier) != 0U) {
          continue;
        }
        auto phi_name = ctx.NextTemp();
        auto* phi = frontier->InsertFront<PhiInst>(alloca->GetType()->GetPointedType(), phi_name);
        phi_map[alloca][frontier] = phi;
        has_phi.insert(frontier);
        if (def_blocks.insert(frontier).second) {
          worklist.push_back(frontier);
        }
      }
    }
  }
}

void RenameInBlock(BasicBlock* block, DominatorTree& dom_tree,
                   const std::vector<AllocaInst*>& allocas,
                   const std::unordered_set<AllocaInst*>& promotable_set, PhiMap& phi_map,
                   RenameStack& stacks, std::vector<Instruction*>& to_delete,
                   Context& ctx) {
  if (!block) return;

  std::unordered_map<AllocaInst*, size_t> push_count;

  for (auto* alloca : allocas) {
    auto alloc_it = phi_map.find(alloca);
    if (alloc_it == phi_map.end()) {
      continue;
    }
    auto phi_it = alloc_it->second.find(block);
    if (phi_it == alloc_it->second.end()) {
      continue;
    }
    stacks[alloca].push_back(phi_it->second);
    ++push_count[alloca];
  }

  std::vector<Instruction*> instructions;
  for (const auto& inst : block->GetInstructions()) {
    instructions.push_back(inst.get());
  }

  for (auto* inst : instructions) {
    if (dynamic_cast<PhiInst*>(inst)) {
      continue;
    }
    if (auto* load = dynamic_cast<LoadInst*>(inst)) {
      auto* alloca = dynamic_cast<AllocaInst*>(load->GetPtr());
      if (!alloca || promotable_set.count(alloca) == 0U) {
        continue;
      }
      Value* current = nullptr;
      auto stack_it = stacks.find(alloca);
      if (stack_it != stacks.end() && !stack_it->second.empty()) {
        current = stack_it->second.back();
      } else {
        current = GetFallbackValue(alloca, ctx);
      }
      load->ReplaceAllUsesWith(current);
      to_delete.push_back(load);
      continue;
    }
    if (auto* store = dynamic_cast<StoreInst*>(inst)) {
      auto* alloca = dynamic_cast<AllocaInst*>(store->GetPtr());
      if (!alloca || promotable_set.count(alloca) == 0U) {
        continue;
      }
      stacks[alloca].push_back(store->GetValue());
      ++push_count[alloca];
      to_delete.push_back(store);
      continue;
    }
  }

  for (auto* succ : block->GetSuccessors()) {
    for (auto* alloca : allocas) {
      auto alloc_it = phi_map.find(alloca);
      if (alloc_it == phi_map.end()) {
        continue;
      }
      auto phi_it = alloc_it->second.find(succ);
      if (phi_it == alloc_it->second.end()) {
        continue;
      }
      Value* current = nullptr;
      auto stack_it = stacks.find(alloca);
      if (stack_it != stacks.end() && !stack_it->second.empty()) {
        current = stack_it->second.back();
      } else {
        current = GetFallbackValue(alloca, ctx);
      }
      phi_it->second->AddIncoming(current, block);
    }
  }

  for (auto* child : dom_tree.GetChildren(block)) {
    RenameInBlock(child, dom_tree, allocas, promotable_set, phi_map, stacks, to_delete,
                  ctx);
  }

  for (auto* alloca : allocas) {
    size_t count = push_count[alloca];
    auto& stack = stacks[alloca];
    while (count-- > 0 && !stack.empty()) {
      stack.pop_back();
    }
  }
}

void CleanupPromotedInstructions(Function& func,
                                 const std::vector<Instruction*>& to_delete) {
  (void)to_delete;
  func.RebuildCFG();
}

void PromoteFunction(Function& func, Context& ctx) {
  func.RebuildCFG();
  std::vector<AllocaInst*> allocas;
  CollectPromotableAllocas(func, allocas);
  if (allocas.empty()) {
    return;
  }

  DominatorTree dom_tree(func);
  dom_tree.Rebuild();

  PhiMap phi_map;
  InsertPhiNodes(ctx, dom_tree, allocas, phi_map);
  std::unordered_set<AllocaInst*> promotable_set(allocas.begin(), allocas.end());

  RenameStack stacks;
  std::vector<Instruction*> to_delete;
  RenameInBlock(func.GetEntry(), dom_tree, allocas, promotable_set, phi_map, stacks,
                to_delete, ctx);
  CleanupPromotedInstructions(func, to_delete);
}

}  // namespace

void RunMem2Reg(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (func && !func->GetBlocks().empty()) {
      PromoteFunction(*func, module.GetContext());
    }
  }
}

}  // namespace ir
