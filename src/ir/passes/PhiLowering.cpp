// 将 SSA PHI 降级为边块 store + 目标块 load，供当前后端 lowering 使用。

#include "ir/IR.h"

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ir {
namespace {

struct PhiCopy {
  AllocaInst* slot = nullptr;
  Value* incoming = nullptr;
};

using EdgeCopyMap =
    std::unordered_map<BasicBlock*, std::vector<PhiCopy>>;  // pred -> copies

std::vector<PhiInst*> CollectPhis(BasicBlock& block) {
  std::vector<PhiInst*> phis;
  for (const auto& inst : block.GetInstructions()) {
    auto* phi = dynamic_cast<PhiInst*>(inst.get());
    if (!phi) {
      break;
    }
    phis.push_back(phi);
  }
  return phis;
}

void RedirectEdge(BasicBlock& pred, BasicBlock& old_succ, BasicBlock& new_succ) {
  auto* term = pred.GetTerminator();
  if (auto* br = dynamic_cast<BranchInst*>(term)) {
    if (br->GetDest() == &old_succ) {
      br->SetOperand(0, &new_succ);
      return;
    }
  } else if (auto* cbr = dynamic_cast<CondBranchInst*>(term)) {
    if (cbr->GetTrueBlock() == &old_succ) {
      cbr->SetOperand(1, &new_succ);
      return;
    }
    if (cbr->GetFalseBlock() == &old_succ) {
      cbr->SetOperand(2, &new_succ);
      return;
    }
  }
  throw std::runtime_error("RunLowerPhiToMemory: predecessor edge redirection failed");
}

void LowerPhiBlock(Function& func, BasicBlock& block, Context& ctx) {
  auto phis = CollectPhis(block);
  if (phis.empty()) {
    return;
  }

  auto* entry = func.GetEntry();
  if (!entry) {
    throw std::runtime_error("RunLowerPhiToMemory: function has no entry block");
  }

  std::vector<Instruction*> to_delete;
  EdgeCopyMap edge_copies;
  std::unordered_map<PhiInst*, AllocaInst*> phi_slots;

  for (auto* phi : phis) {
    auto slot_name = phi->GetName().empty() ? ctx.NextTemp() : phi->GetName() + ".slot";
    auto load_name = phi->GetName().empty() ? ctx.NextTemp() : phi->GetName();
    auto* slot =
        entry->InsertFront<AllocaInst>(Type::GetPointerType(phi->GetType()), slot_name);
    phi_slots.emplace(phi, slot);
    for (size_t i = 0; i < phi->GetNumIncoming(); ++i) {
      edge_copies[phi->GetIncomingBlock(i)].push_back({slot, phi->GetIncomingValue(i)});
    }
    auto* load = block.InsertFront<LoadInst>(phi->GetType(), slot, load_name);
    phi->ReplaceAllUsesWith(load);
    to_delete.push_back(phi);
  }

  for (auto& [pred, copies] : edge_copies) {
    if (!pred) {
      continue;
    }
    std::string edge_name = pred->GetName() + ".to." + block.GetName() + ".phi";
    auto* edge_block = func.CreateBlock(edge_name);
    RedirectEdge(*pred, block, *edge_block);
    std::vector<std::pair<Value*, AllocaInst*>> resolved_copies;
    for (const auto& copy : copies) {
      Value* incoming = copy.incoming;
      if (auto* incoming_phi = dynamic_cast<PhiInst*>(incoming)) {
        auto it = phi_slots.find(incoming_phi);
        if (it != phi_slots.end()) {
          incoming =
              edge_block->Append<LoadInst>(incoming_phi->GetType(), it->second, ctx.NextTemp());
        }
      }
      resolved_copies.push_back({incoming, copy.slot});
    }
    for (const auto& [incoming, slot] : resolved_copies) {
      edge_block->Append<StoreInst>(Type::GetVoidType(), incoming, slot);
    }
    edge_block->Append<BranchInst>(&block);
    for (auto* phi : phis) {
      phi->ReplaceIncomingBlock(pred, edge_block);
    }
  }

  for (auto* inst : to_delete) {
    block.EraseInstruction(inst);
  }
}

}  // namespace

void RunLowerPhiToMemory(Module& module) {
  for (const auto& func_ptr : module.GetFunctions()) {
    auto* func = func_ptr.get();
    if (!func || func->GetBlocks().empty()) {
      continue;
    }

    std::vector<BasicBlock*> blocks;
    for (const auto& block_ptr : func->GetBlocks()) {
      if (block_ptr) {
        blocks.push_back(block_ptr.get());
      }
    }
    for (auto* block : blocks) {
      if (block) {
        LowerPhiBlock(*func, *block, module.GetContext());
      }
    }
    func->RebuildCFG();
  }
}

}  // namespace ir
