// 局部内存冗余优化：
// - 基本块内 store-to-load forwarding
// - 基本块内重复 load 消除
// - 对 alias 保守：任意 store/call 都会清空已有内存状态

#include "ir/IR.h"

#include <unordered_map>
#include <vector>

namespace ir {
namespace {

using MemState = std::unordered_map<Value*, Value*>;

bool RunOnBlock(BasicBlock& block) {
  bool changed = false;
  MemState known_values;
  std::unordered_map<Value*, Value*> loaded_from_ptr;
  std::vector<Instruction*> to_delete;

  for (const auto& inst_ptr : block.GetInstructions()) {
    auto* inst = inst_ptr.get();
    if (!inst) continue;

    if (auto* load = dynamic_cast<LoadInst*>(inst)) {
      auto it = known_values.find(load->GetPtr());
      if (it != known_values.end()) {
        load->ReplaceAllUsesWith(it->second);
        to_delete.push_back(load);
        changed = true;
      } else {
        known_values[load->GetPtr()] = load;
      }
      loaded_from_ptr[load] = load->GetPtr();
      continue;
    }

    if (auto* store = dynamic_cast<StoreInst*>(inst)) {
      auto loaded_it = loaded_from_ptr.find(store->GetValue());
      if (loaded_it != loaded_from_ptr.end() &&
          loaded_it->second == store->GetPtr()) {
        to_delete.push_back(store);
        changed = true;
        continue;
      }

      for (auto it = loaded_from_ptr.begin(); it != loaded_from_ptr.end();) {
        if (it->first != store->GetValue()) {
          it = loaded_from_ptr.erase(it);
        } else {
          ++it;
        }
      }
      known_values.clear();
      known_values[store->GetPtr()] = store->GetValue();
      continue;
    }

    if (dynamic_cast<CallInst*>(inst)) {
      known_values.clear();
      loaded_from_ptr.clear();
      continue;
    }
  }

  for (auto* inst : to_delete) {
    block.EraseInstruction(inst);
  }
  return changed;
}

}  // namespace

void RunLocalMemOpt(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (!func) continue;
    for (const auto& block : func->GetBlocks()) {
      if (block) {
        RunOnBlock(*block);
      }
    }
  }
}

}  // namespace ir
