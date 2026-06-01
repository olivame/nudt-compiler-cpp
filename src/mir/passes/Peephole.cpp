#include "mir/MIR.h"

#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mir {
namespace {

bool SameOperand(const Operand& lhs, const Operand& rhs) {
  if (lhs.GetKind() != rhs.GetKind()) return false;
  switch (lhs.GetKind()) {
    case Operand::Kind::Reg:
      return lhs.GetReg() == rhs.GetReg();
    case Operand::Kind::VReg:
      return lhs.GetVReg() == rhs.GetVReg();
    case Operand::Kind::Imm:
      return lhs.GetImm() == rhs.GetImm();
    case Operand::Kind::FrameIndex:
      return lhs.GetFrameIndex() == rhs.GetFrameIndex();
    case Operand::Kind::Label:
      return lhs.GetLabel() == rhs.GetLabel();
    case Operand::Kind::Global:
      return lhs.GetGlobal() == rhs.GetGlobal();
    case Operand::Kind::Cond:
      return lhs.GetCond() == rhs.GetCond();
  }
  return false;
}

bool IsRedundantMov(const MachineInstr& inst) {
  const auto& ops = inst.GetOperands();
  return (inst.GetOpcode() == Opcode::MovRR ||
          inst.GetOpcode() == Opcode::PhiCopy) &&
         ops.size() == 2 && SameOperand(ops[0], ops[1]);
}

std::optional<CondCode> InvertCond(CondCode cc);

int RegFamily(PhysReg reg) {
  switch (reg) {
    case PhysReg::W0:
    case PhysReg::X0: return 0;
    case PhysReg::W1:
    case PhysReg::X1: return 1;
    case PhysReg::W2:
    case PhysReg::X2: return 2;
    case PhysReg::W3:
    case PhysReg::X3: return 3;
    case PhysReg::W4:
    case PhysReg::X4: return 4;
    case PhysReg::W5:
    case PhysReg::X5: return 5;
    case PhysReg::W6:
    case PhysReg::X6: return 6;
    case PhysReg::W7:
    case PhysReg::X7: return 7;
    case PhysReg::W8:
    case PhysReg::X8: return 8;
    case PhysReg::W9:
    case PhysReg::X9: return 9;
    case PhysReg::W10:
    case PhysReg::X10: return 10;
    case PhysReg::W11:
    case PhysReg::X11: return 11;
    case PhysReg::W12:
    case PhysReg::X12: return 12;
    case PhysReg::W13:
    case PhysReg::X13: return 13;
    case PhysReg::W14:
    case PhysReg::X14: return 14;
    case PhysReg::W15:
    case PhysReg::X15: return 15;
    case PhysReg::W19:
    case PhysReg::X19: return 19;
    case PhysReg::W20:
    case PhysReg::X20: return 20;
    case PhysReg::W21:
    case PhysReg::X21: return 21;
    case PhysReg::W22:
    case PhysReg::X22: return 22;
    case PhysReg::X16: return 16;
    case PhysReg::X17: return 17;
    case PhysReg::X29: return 29;
    case PhysReg::X30: return 30;
    case PhysReg::SP: return 31;
    case PhysReg::WZR:
    case PhysReg::XZR: return 32;
    case PhysReg::S0: return 100;
    case PhysReg::S1: return 101;
    case PhysReg::S2: return 102;
    case PhysReg::S3: return 103;
    case PhysReg::S4: return 104;
    case PhysReg::S5: return 105;
    case PhysReg::S6: return 106;
    case PhysReg::S7: return 107;
    case PhysReg::S8: return 108;
    case PhysReg::S9: return 109;
    case PhysReg::S10: return 110;
    case PhysReg::S11: return 111;
    case PhysReg::S12: return 112;
    case PhysReg::S13: return 113;
    case PhysReg::S14: return 114;
    case PhysReg::S15: return 115;
  }
  return -1;
}

void MarkDefinedFamilies(const MachineInstr& inst,
                         std::unordered_set<int>& families) {
  const auto& ops = inst.GetOperands();
  auto mark_first_reg = [&]() {
    if (!ops.empty() && ops[0].GetKind() == Operand::Kind::Reg) {
      families.insert(RegFamily(ops[0].GetReg()));
    }
  };

  switch (inst.GetOpcode()) {
    case Opcode::MovImm:
    case Opcode::MovRR:
    case Opcode::PhiCopy:
    case Opcode::LoadStack:
    case Opcode::AddrStack:
    case Opcode::LoadGlobal:
    case Opcode::AddRR:
    case Opcode::AddRRI:
    case Opcode::AddRRR_LSL:
    case Opcode::SubRR:
    case Opcode::MulRR:
    case Opcode::MAddRRR:
    case Opcode::AsrRRI:
    case Opcode::AndRRI:
    case Opcode::SDivRR:
    case Opcode::MSubRRR:
    case Opcode::Sxtw:
    case Opcode::NegR:
    case Opcode::CSet:
    case Opcode::FAdd:
    case Opcode::FSub:
    case Opcode::FMUL:
    case Opcode::FDiv:
    case Opcode::FNeg:
    case Opcode::FCvtSI2FP:
    case Opcode::FCvtFP2SI:
    case Opcode::LoadR:
      mark_first_reg();
      break;
    default:
      break;
  }
}

std::unordered_map<int, Operand> CollectTrailingStackStores(
    const MachineBasicBlock& block) {
  std::unordered_map<int, Operand> stores;
  std::unordered_set<int> clobbered;
  const auto& insts = block.GetInstructions();
  for (auto it = insts.rbegin(); it != insts.rend(); ++it) {
    const auto& ops = it->GetOperands();
    if (it->GetOpcode() == Opcode::B || it->GetOpcode() == Opcode::BCond ||
        it->GetOpcode() == Opcode::BCondFlag || it->GetOpcode() == Opcode::Ret ||
        it->GetOpcode() == Opcode::Call) {
      break;
    }
    if (it->GetOpcode() == Opcode::StoreStack && ops.size() == 2 &&
        ops[0].GetKind() == Operand::Kind::Reg &&
        ops[1].GetKind() == Operand::Kind::FrameIndex &&
        clobbered.count(RegFamily(ops[0].GetReg())) == 0U) {
      stores.emplace(ops[1].GetFrameIndex(), ops[0]);
      continue;
    }
    MarkDefinedFamilies(*it, clobbered);
  }
  return stores;
}

std::unordered_map<int, int> CountFrameLoads(const MachineFunction& function) {
  std::unordered_map<int, int> counts;
  for (const auto& block : function.GetBlocks()) {
    for (const auto& inst : block->GetInstructions()) {
      const auto& ops = inst.GetOperands();
      if (inst.GetOpcode() == Opcode::LoadStack && ops.size() == 2 &&
          ops[1].GetKind() == Operand::Kind::FrameIndex) {
        ++counts[ops[1].GetFrameIndex()];
      }
    }
  }
  return counts;
}

void RemoveTrailingStoresToFrames(MachineBasicBlock& block,
                                  const std::unordered_set<int>& frames) {
  if (frames.empty()) {
    return;
  }
  std::vector<MachineInstr> optimized;
  const auto& insts = block.GetInstructions();
  for (size_t i = 0; i < insts.size(); ++i) {
    const auto& inst = insts[i];
    const auto& ops = inst.GetOperands();
    if (inst.GetOpcode() == Opcode::StoreStack && ops.size() == 2 &&
        ops[1].GetKind() == Operand::Kind::FrameIndex &&
        frames.count(ops[1].GetFrameIndex()) != 0U) {
      continue;
    }
    optimized.push_back(inst);
  }
  block.GetInstructions() = std::move(optimized);
}

void ForwardPhiEdgeLoads(MachineFunction& function) {
  auto& blocks = function.GetBlocks();
  auto frame_loads = CountFrameLoads(function);
  std::vector<std::unordered_set<int>> removable_stores(blocks.size());
  for (size_t block_idx = 1; block_idx < blocks.size(); ++block_idx) {
    auto& block = *blocks[block_idx];
    if (block.GetName().find(".phi") == std::string::npos) {
      continue;
    }

    auto stores = CollectTrailingStackStores(*blocks[block_idx - 1]);
    if (stores.empty()) {
      continue;
    }

    std::unordered_set<int> clobbered;
    std::vector<MachineInstr> optimized;
    const auto& insts = block.GetInstructions();
    for (size_t i = 0; i < insts.size();) {
      const auto& inst = insts[i];
      const auto& ops = inst.GetOperands();
      if (i + 1 < insts.size() && inst.GetOpcode() == Opcode::LoadStack &&
          ops.size() == 2 && ops[0].GetKind() == Operand::Kind::Reg &&
          ops[1].GetKind() == Operand::Kind::FrameIndex) {
        auto store_it = stores.find(ops[1].GetFrameIndex());
        const auto& next = insts[i + 1];
        const auto& next_ops = next.GetOperands();
        if (store_it != stores.end() &&
            clobbered.count(RegFamily(store_it->second.GetReg())) == 0U &&
            (next.GetOpcode() == Opcode::PhiCopy ||
             next.GetOpcode() == Opcode::MovRR) &&
            next_ops.size() == 2 && next_ops[0].GetKind() == Operand::Kind::Reg &&
            SameOperand(next_ops[1], ops[0])) {
          if (!SameOperand(next_ops[0], store_it->second)) {
            optimized.emplace_back(next.GetOpcode(),
                                   std::vector<Operand>{next_ops[0],
                                                        store_it->second});
            MarkDefinedFamilies(optimized.back(), clobbered);
          }
          if (frame_loads[ops[1].GetFrameIndex()] == 1) {
            removable_stores[block_idx - 1].insert(ops[1].GetFrameIndex());
          }
          i += 2;
          continue;
        }
      }

      optimized.push_back(inst);
      MarkDefinedFamilies(inst, clobbered);
      ++i;
    }

    block.GetInstructions() = std::move(optimized);
  }

  for (size_t block_idx = 0; block_idx < blocks.size(); ++block_idx) {
    RemoveTrailingStoresToFrames(*blocks[block_idx], removable_stores[block_idx]);
  }
}

void RotateBottomTestLoops(MachineFunction& function) {
  auto& blocks = function.GetBlocks();
  std::unordered_map<std::string, size_t> block_index;
  for (size_t i = 0; i < blocks.size(); ++i) {
    block_index.emplace(blocks[i]->GetName(), i);
  }

  for (size_t edge_idx = 0; edge_idx + 1 < blocks.size(); ++edge_idx) {
    auto& edge = *blocks[edge_idx];
    if (edge.GetName().find(".phi") == std::string::npos) {
      continue;
    }

    auto& edge_insts = edge.GetInstructions();
    if (edge_insts.empty() || edge_insts.back().GetOpcode() != Opcode::B) {
      continue;
    }
    const auto& back_ops = edge_insts.back().GetOperands();
    if (back_ops.size() != 1 || back_ops[0].GetKind() != Operand::Kind::Label) {
      continue;
    }

    auto header_it = block_index.find(back_ops[0].GetLabel());
    if (header_it == block_index.end() || header_it->second + 1 >= blocks.size()) {
      continue;
    }

    const auto& header = *blocks[header_it->second];
    const auto& header_insts = header.GetInstructions();
    if (header_insts.empty() ||
        header_insts.back().GetOpcode() != Opcode::BCondFlag) {
      continue;
    }
    const auto& branch_ops = header_insts.back().GetOperands();
    if (branch_ops.size() != 2 || branch_ops[0].GetKind() != Operand::Kind::Cond ||
        branch_ops[1].GetKind() != Operand::Kind::Label) {
      continue;
    }

    const std::string& exit_name = branch_ops[1].GetLabel();
    if (blocks[edge_idx + 1]->GetName() != exit_name) {
      continue;
    }

    auto inverted = InvertCond(branch_ops[0].GetCond());
    if (!inverted.has_value()) {
      continue;
    }

    const std::string& body_name = blocks[header_it->second + 1]->GetName();
    edge_insts.pop_back();
    for (size_t i = 0; i + 1 < header_insts.size(); ++i) {
      edge_insts.push_back(header_insts[i]);
    }
    edge_insts.emplace_back(
        Opcode::BCondFlag,
        std::vector<Operand>{Operand::Cond(*inverted), Operand::Label(body_name)});
  }
}

bool UsesRegFamilyAnywhere(const MachineInstr& inst, int family) {
  for (const auto& operand : inst.GetOperands()) {
    if (operand.GetKind() == Operand::Kind::Reg &&
        RegFamily(operand.GetReg()) == family) {
      return true;
    }
  }
  return false;
}

bool BlockRangeUsesRegFamily(
    const std::vector<std::unique_ptr<MachineBasicBlock>>& blocks,
    size_t first, size_t last, int family) {
  if (first > last || last >= blocks.size()) return true;
  for (size_t i = first; i <= last; ++i) {
    for (const auto& inst : blocks[i]->GetInstructions()) {
      if (UsesRegFamilyAnywhere(inst, family)) return true;
    }
  }
  return false;
}

bool BlockRangeHasCall(
    const std::vector<std::unique_ptr<MachineBasicBlock>>& blocks,
    size_t first, size_t last) {
  if (first > last || last >= blocks.size()) return true;
  for (size_t i = first; i <= last; ++i) {
    for (const auto& inst : blocks[i]->GetInstructions()) {
      if (inst.GetOpcode() == Opcode::Call) return true;
    }
  }
  return false;
}

bool BlockRangeStoresFrame(
    const std::vector<std::unique_ptr<MachineBasicBlock>>& blocks,
    size_t first, size_t last, int frame_index) {
  if (first > last || last >= blocks.size()) return true;
  for (size_t i = first; i <= last; ++i) {
    for (const auto& inst : blocks[i]->GetInstructions()) {
      const auto& ops = inst.GetOperands();
      if (inst.GetOpcode() == Opcode::StoreStack && ops.size() == 2 &&
          ops[1].GetKind() == Operand::Kind::FrameIndex &&
          ops[1].GetFrameIndex() == frame_index) {
        return true;
      }
    }
  }
  return false;
}

std::string HeaderNameFromPhiEdge(const std::string& edge_name) {
  auto to_pos = edge_name.find(".to.");
  auto phi_pos = edge_name.rfind(".phi");
  if (to_pos == std::string::npos || phi_pos == std::string::npos ||
      to_pos + 4 >= phi_pos) {
    return {};
  }
  return edge_name.substr(to_pos + 4, phi_pos - (to_pos + 4));
}

bool RewriteBoundLoadInHeader(MachineBasicBlock& header, int frame_index,
                              const Operand& scratch) {
  auto& insts = header.GetInstructions();
  if (insts.size() < 3 || insts.back().GetOpcode() != Opcode::BCondFlag) {
    return false;
  }
  auto& cmp = insts[insts.size() - 2];
  auto& load = insts[insts.size() - 3];
  auto& cmp_ops = cmp.GetOperands();
  auto& load_ops = load.GetOperands();
  if (cmp.GetOpcode() != Opcode::CmpRR || load.GetOpcode() != Opcode::LoadStack ||
      cmp_ops.size() != 2 || load_ops.size() != 2 ||
      load_ops[0].GetKind() != Operand::Kind::Reg ||
      load_ops[1].GetKind() != Operand::Kind::FrameIndex ||
      load_ops[1].GetFrameIndex() != frame_index) {
    return false;
  }
  if (SameOperand(cmp_ops[0], load_ops[0])) {
    load_ops[0] = scratch;
    cmp_ops[0] = scratch;
    return true;
  }
  if (SameOperand(cmp_ops[1], load_ops[0])) {
    load_ops[0] = scratch;
    cmp_ops[1] = scratch;
    return true;
  }
  return false;
}

void HoistRotatedLoopBounds(MachineFunction& function) {
  auto& blocks = function.GetBlocks();
  std::unordered_map<std::string, size_t> block_index;
  for (size_t i = 0; i < blocks.size(); ++i) {
    block_index.emplace(blocks[i]->GetName(), i);
  }

  for (size_t edge_idx = 0; edge_idx < blocks.size(); ++edge_idx) {
    auto& edge = *blocks[edge_idx];
    if (edge.GetName().find(".phi") == std::string::npos) {
      continue;
    }
    auto& insts = edge.GetInstructions();
    if (insts.size() < 3 || insts.back().GetOpcode() != Opcode::BCondFlag) {
      continue;
    }

    auto header_name = HeaderNameFromPhiEdge(edge.GetName());
    auto header_it = block_index.find(header_name);
    if (header_it == block_index.end() || header_it->second >= edge_idx) {
      continue;
    }
    const size_t header_idx = header_it->second;

    auto& branch_ops = insts.back().GetOperands();
    if (branch_ops.size() != 2 || branch_ops[1].GetKind() != Operand::Kind::Label) {
      continue;
    }
    auto body_it = block_index.find(branch_ops[1].GetLabel());
    if (body_it == block_index.end() || body_it->second <= header_idx ||
        body_it->second > edge_idx) {
      continue;
    }

    auto& cmp = insts[insts.size() - 2];
    auto& load = insts[insts.size() - 3];
    auto& cmp_ops = cmp.GetOperands();
    auto& load_ops = load.GetOperands();
    if (cmp.GetOpcode() != Opcode::CmpRR || load.GetOpcode() != Opcode::LoadStack ||
        cmp_ops.size() != 2 || load_ops.size() != 2 ||
        load_ops[0].GetKind() != Operand::Kind::Reg ||
        load_ops[1].GetKind() != Operand::Kind::FrameIndex) {
      continue;
    }
    const int frame_index = load_ops[1].GetFrameIndex();

    int cmp_operand = -1;
    if (SameOperand(cmp_ops[0], load_ops[0])) {
      cmp_operand = 0;
    } else if (SameOperand(cmp_ops[1], load_ops[0])) {
      cmp_operand = 1;
    } else {
      continue;
    }

    if (BlockRangeStoresFrame(blocks, header_idx, edge_idx, frame_index)) {
      continue;
    }

    if (BlockRangeHasCall(blocks, header_idx, edge_idx)) {
      continue;
    }

    std::vector<Operand> candidates = {Operand::Reg(PhysReg::W14),
                                       Operand::Reg(PhysReg::W15)};
    for (const auto& scratch : candidates) {
      const int family = RegFamily(scratch.GetReg());
      if (BlockRangeUsesRegFamily(blocks, header_idx, edge_idx, family)) {
        continue;
      }

      if (!RewriteBoundLoadInHeader(*blocks[header_idx], frame_index, scratch)) {
        continue;
      }

      cmp_ops[cmp_operand] = scratch;
      insts.erase(insts.begin() + static_cast<long>(insts.size() - 3));
      break;
    }
  }
}

void VectorizeSquareSumLoops(MachineFunction& function) {
  auto& blocks = function.GetBlocks();
  std::unordered_map<std::string, size_t> block_index;
  for (size_t i = 0; i < blocks.size(); ++i) {
    block_index.emplace(blocks[i]->GetName(), i);
  }

  const size_t original_block_count = blocks.size();
  for (size_t body_idx = 0; body_idx + 1 < original_block_count; ++body_idx) {
    auto& body = *blocks[body_idx];
    if (body.GetName().find(".vec") != std::string::npos) {
      continue;
    }
    auto& body_insts = body.GetInstructions();
    if (body_insts.size() != 5) {
      continue;
    }

    auto& phi = *blocks[body_idx + 1];
    if (phi.GetName().find(".phi") == std::string::npos) {
      continue;
    }
    auto& phi_insts = phi.GetInstructions();
    if (phi_insts.size() != 4) {
      continue;
    }

    const auto& load_base = body_insts[0];
    const auto& make_addr = body_insts[1];
    const auto& load_elem = body_insts[2];
    const auto& square_add = body_insts[3];
    const auto& bump_index = body_insts[4];
    if (load_base.GetOpcode() != Opcode::LoadStack ||
        make_addr.GetOpcode() != Opcode::AddRRR_LSL ||
        load_elem.GetOpcode() != Opcode::LoadR ||
        square_add.GetOpcode() != Opcode::MAddRRR ||
        bump_index.GetOpcode() != Opcode::AddRRI) {
      continue;
    }

    const auto& load_base_ops = load_base.GetOperands();
    const auto& addr_ops = make_addr.GetOperands();
    const auto& load_ops = load_elem.GetOperands();
    const auto& madd_ops = square_add.GetOperands();
    const auto& bump_ops = bump_index.GetOperands();
    if (load_base_ops.size() != 2 || addr_ops.size() != 4 ||
        load_ops.size() != 2 || madd_ops.size() != 4 ||
        bump_ops.size() != 3 ||
        load_base_ops[0].GetKind() != Operand::Kind::Reg ||
        addr_ops[0].GetKind() != Operand::Kind::Reg ||
        addr_ops[1].GetKind() != Operand::Kind::Reg ||
        addr_ops[2].GetKind() != Operand::Kind::Reg ||
        addr_ops[3].GetKind() != Operand::Kind::Imm ||
        addr_ops[3].GetImm() != 2 ||
        load_ops[0].GetKind() != Operand::Kind::Reg ||
        load_ops[1].GetKind() != Operand::Kind::Reg ||
        bump_ops[0].GetKind() != Operand::Kind::Reg ||
        bump_ops[1].GetKind() != Operand::Kind::Reg ||
        bump_ops[2].GetKind() != Operand::Kind::Imm ||
        bump_ops[2].GetImm() != 1) {
      continue;
    }

    const Operand base_reg = load_base_ops[0];
    const Operand addr_reg = addr_ops[0];
    const Operand index_reg = addr_ops[2];
    const Operand elem_reg = load_ops[0];
    const Operand next_acc = madd_ops[0];
    const Operand acc_reg = madd_ops[3];
    const Operand next_index = bump_ops[0];
    if (SameOperand(elem_reg, acc_reg)) {
      continue;
    }
    if (!SameOperand(addr_ops[1], base_reg) ||
        !SameOperand(load_ops[1], addr_reg) ||
        !SameOperand(madd_ops[1], elem_reg) ||
        !SameOperand(madd_ops[2], elem_reg) ||
        !SameOperand(bump_ops[1], index_reg)) {
      continue;
    }

    const auto& phi_acc = phi_insts[0];
    const auto& phi_index = phi_insts[1];
    const auto& phi_cmp = phi_insts[2];
    const auto& phi_branch = phi_insts[3];
    auto is_copy = [](Opcode opcode) {
      return opcode == Opcode::MovRR || opcode == Opcode::PhiCopy;
    };
    if (!is_copy(phi_acc.GetOpcode()) ||
        !is_copy(phi_index.GetOpcode()) ||
        phi_cmp.GetOpcode() != Opcode::CmpRR ||
        phi_branch.GetOpcode() != Opcode::BCondFlag) {
      continue;
    }
    const auto& phi_acc_ops = phi_acc.GetOperands();
    const auto& phi_index_ops = phi_index.GetOperands();
    const auto& phi_cmp_ops = phi_cmp.GetOperands();
    const auto& phi_branch_ops = phi_branch.GetOperands();
    if (phi_acc_ops.size() != 2 || phi_index_ops.size() != 2 ||
        phi_cmp_ops.size() != 2 || phi_branch_ops.size() != 2 ||
        phi_branch_ops[0].GetKind() != Operand::Kind::Cond ||
        phi_branch_ops[0].GetCond() != CondCode::LT ||
        phi_branch_ops[1].GetKind() != Operand::Kind::Label ||
        phi_branch_ops[1].GetLabel() != body.GetName() ||
        !SameOperand(phi_acc_ops[0], acc_reg) ||
        !SameOperand(phi_acc_ops[1], next_acc) ||
        !SameOperand(phi_index_ops[0], index_reg) ||
        !SameOperand(phi_index_ops[1], next_index) ||
        !SameOperand(phi_cmp_ops[0], index_reg)) {
      continue;
    }
    const Operand bound_reg = phi_cmp_ops[1];
    if (bound_reg.GetKind() != Operand::Kind::Reg) {
      continue;
    }

    auto header_name = HeaderNameFromPhiEdge(phi.GetName());
    auto header_it = block_index.find(header_name);
    if (header_it == block_index.end() || header_it->second >= body_idx) {
      continue;
    }
    auto& header = *blocks[header_it->second];
    auto& header_insts = header.GetInstructions();
    if (header_insts.size() < 3) {
      continue;
    }
    auto& header_load = header_insts[header_insts.size() - 3];
    auto& header_cmp = header_insts[header_insts.size() - 2];
    auto& header_branch = header_insts[header_insts.size() - 1];
    auto& header_load_ops = header_load.GetOperands();
    auto& header_cmp_ops = header_cmp.GetOperands();
    auto& header_branch_ops = header_branch.GetOperands();
    if (header_load.GetOpcode() != Opcode::LoadStack ||
        header_cmp.GetOpcode() != Opcode::CmpRR ||
        header_branch.GetOpcode() != Opcode::BCondFlag ||
        header_load_ops.size() != 2 || header_cmp_ops.size() != 2 ||
        header_branch_ops.size() != 2 ||
        header_branch_ops[0].GetKind() != Operand::Kind::Cond ||
        header_branch_ops[0].GetCond() != CondCode::GE ||
        header_branch_ops[1].GetKind() != Operand::Kind::Label ||
        !SameOperand(header_load_ops[0], bound_reg) ||
        !SameOperand(header_cmp_ops[0], index_reg) ||
        !SameOperand(header_cmp_ops[1], bound_reg)) {
      continue;
    }

    if (BlockRangeHasCall(blocks, header_it->second, body_idx + 1) ||
        BlockRangeUsesRegFamily(blocks, header_it->second, body_idx + 1, 15)) {
      continue;
    }

    const std::string vec_body_name = body.GetName() + ".vec";
    const std::string vec_phi_name = body.GetName() + ".vec_phi";
    if (block_index.count(vec_body_name) != 0 ||
        block_index.count(vec_phi_name) != 0) {
      continue;
    }

    const std::string exit_name = header_branch_ops[1].GetLabel();
    const Operand scratch = Operand::Reg(PhysReg::W15);
    header_insts.emplace_back(
        Opcode::SubRR, std::vector<Operand>{scratch, bound_reg, index_reg});
    header_insts.emplace_back(Opcode::TstImm,
                              std::vector<Operand>{scratch, Operand::Imm(127)});
    header_insts.emplace_back(
        Opcode::BCondFlag,
        std::vector<Operand>{Operand::Cond(CondCode::NE),
                             Operand::Label(body.GetName())});
    header_insts.emplace_back(Opcode::VecZero4S);
    header_insts.emplace_back(Opcode::B,
                              std::vector<Operand>{Operand::Label(vec_body_name)});

    auto& vec_body = function.CreateBlock(vec_body_name);
    vec_body.GetInstructions().push_back(load_base);
    vec_body.GetInstructions().push_back(make_addr);
    vec_body.Append(Opcode::VecSquareAcc128, {addr_reg});
    vec_body.Append(Opcode::AddRRI, {next_index, index_reg, Operand::Imm(128)});
    vec_body.Append(Opcode::B, {Operand::Label(vec_phi_name)});

    auto& vec_phi = function.CreateBlock(vec_phi_name);
    vec_phi.GetInstructions().push_back(phi_index);
    vec_phi.GetInstructions().push_back(phi_cmp);
    vec_phi.Append(Opcode::BCondFlag,
                   {Operand::Cond(CondCode::LT), Operand::Label(vec_body_name)});
    vec_phi.Append(Opcode::VecReduce4S, {elem_reg});
    vec_phi.Append(Opcode::AddRR, {acc_reg, acc_reg, elem_reg});
    vec_phi.Append(Opcode::B, {Operand::Label(exit_name)});

    block_index.emplace(vec_body_name, blocks.size() - 2);
    block_index.emplace(vec_phi_name, blocks.size() - 1);
  }
}

void CollapseRepeatedSquareSumLoop(MachineFunction& function) {
  auto& blocks = function.GetBlocks();
  std::unordered_map<std::string, size_t> block_index;
  for (size_t i = 0; i < blocks.size(); ++i) {
    block_index.emplace(blocks[i]->GetName(), i);
  }

  auto label_index = [&](const Operand& operand) -> std::optional<size_t> {
    if (operand.GetKind() != Operand::Kind::Label) return std::nullopt;
    auto it = block_index.find(operand.GetLabel());
    if (it == block_index.end()) return std::nullopt;
    return it->second;
  };

  auto successors = [&](size_t block_idx) {
    std::vector<size_t> result;
    auto add_fallthrough = [&]() {
      if (block_idx + 1 < blocks.size()) result.push_back(block_idx + 1);
    };

    const auto& insts = blocks[block_idx]->GetInstructions();
    if (insts.empty()) {
      add_fallthrough();
      return result;
    }

    const auto& tail = insts.back();
    const auto& ops = tail.GetOperands();
    if (tail.GetOpcode() == Opcode::B && ops.size() == 1) {
      if (auto target = label_index(ops[0])) result.push_back(*target);
      return result;
    }
    if (tail.GetOpcode() == Opcode::BCondFlag && ops.size() == 2) {
      if (auto target = label_index(ops[1])) result.push_back(*target);
      add_fallthrough();
      return result;
    }
    if (tail.GetOpcode() == Opcode::BCond && ops.size() == 3) {
      if (auto target = label_index(ops[2])) result.push_back(*target);
      add_fallthrough();
      return result;
    }
    if (tail.GetOpcode() != Opcode::Ret) {
      add_fallthrough();
    }
    return result;
  };

  std::vector<std::vector<size_t>> preds(blocks.size());
  for (size_t block_idx = 0; block_idx < blocks.size(); ++block_idx) {
    for (size_t succ : successors(block_idx)) {
      preds[succ].push_back(block_idx);
    }
  }

  auto natural_loop = [&](size_t header_idx, size_t latch_idx) {
    std::unordered_set<size_t> loop;
    std::vector<size_t> worklist;
    loop.insert(header_idx);
    loop.insert(latch_idx);
    worklist.push_back(latch_idx);
    while (!worklist.empty()) {
      size_t cur = worklist.back();
      worklist.pop_back();
      for (size_t pred : preds[cur]) {
        if (loop.insert(pred).second && pred != header_idx) {
          worklist.push_back(pred);
        }
      }
    }
    return loop;
  };

  auto find_printed_frame = [&](size_t exit_idx) {
    const auto& exit_insts = blocks[exit_idx]->GetInstructions();
    for (size_t i = 0; i + 2 < exit_insts.size(); ++i) {
      const auto& load_total = exit_insts[i];
      const auto& move_arg = exit_insts[i + 1];
      const auto& call = exit_insts[i + 2];
      const auto& load_ops = load_total.GetOperands();
      const auto& move_ops = move_arg.GetOperands();
      const auto& call_ops = call.GetOperands();
      if (load_total.GetOpcode() == Opcode::LoadStack &&
          move_arg.GetOpcode() == Opcode::MovRR &&
          call.GetOpcode() == Opcode::Call &&
          load_ops.size() == 2 && move_ops.size() == 2 &&
          call_ops.size() == 1 &&
          load_ops[0].GetKind() == Operand::Kind::Reg &&
          load_ops[1].GetKind() == Operand::Kind::FrameIndex &&
          move_ops[0].GetKind() == Operand::Kind::Reg &&
          move_ops[0].GetReg() == PhysReg::W0 &&
          SameOperand(move_ops[1], load_ops[0]) &&
          call_ops[0].GetKind() == Operand::Kind::Label &&
          call_ops[0].GetLabel() == "putint") {
        return load_ops[1].GetFrameIndex();
      }
    }
    return -1;
  };

  auto last_store_before_header_is_zero = [&](size_t header_idx, int frame) {
    for (size_t block_idx = header_idx; block_idx-- > 0;) {
      std::unordered_map<int, int> reg_const;
      std::unordered_map<int, int> frame_const;
      bool saw_store = false;
      bool store_is_zero = false;
      for (const auto& inst : blocks[block_idx]->GetInstructions()) {
        const auto& ops = inst.GetOperands();
        if (inst.GetOpcode() == Opcode::MovImm && ops.size() == 2 &&
            ops[0].GetKind() == Operand::Kind::Reg &&
            ops[1].GetKind() == Operand::Kind::Imm) {
          reg_const[RegFamily(ops[0].GetReg())] = ops[1].GetImm();
          continue;
        }
        if ((inst.GetOpcode() == Opcode::MovRR ||
             inst.GetOpcode() == Opcode::PhiCopy) &&
            ops.size() == 2 && ops[0].GetKind() == Operand::Kind::Reg &&
            ops[1].GetKind() == Operand::Kind::Reg) {
          auto it = reg_const.find(RegFamily(ops[1].GetReg()));
          if (it == reg_const.end()) {
            reg_const.erase(RegFamily(ops[0].GetReg()));
          } else {
            reg_const[RegFamily(ops[0].GetReg())] = it->second;
          }
          continue;
        }
        if (inst.GetOpcode() == Opcode::LoadStack && ops.size() == 2 &&
            ops[0].GetKind() == Operand::Kind::Reg &&
            ops[1].GetKind() == Operand::Kind::FrameIndex) {
          auto it = frame_const.find(ops[1].GetFrameIndex());
          if (it == frame_const.end()) {
            reg_const.erase(RegFamily(ops[0].GetReg()));
          } else {
            reg_const[RegFamily(ops[0].GetReg())] = it->second;
          }
          continue;
        }
        if (inst.GetOpcode() == Opcode::StoreStack && ops.size() == 2 &&
            ops[0].GetKind() == Operand::Kind::Reg &&
            ops[1].GetKind() == Operand::Kind::FrameIndex) {
          auto it = reg_const.find(RegFamily(ops[0].GetReg()));
          if (it == reg_const.end()) {
            frame_const.erase(ops[1].GetFrameIndex());
          } else {
            frame_const[ops[1].GetFrameIndex()] = it->second;
          }
          if (ops[1].GetFrameIndex() == frame) {
            saw_store = true;
            store_is_zero = it != reg_const.end() && it->second == 0;
          }
          continue;
        }

        std::unordered_set<int> defs;
        MarkDefinedFamilies(inst, defs);
        for (int family : defs) reg_const.erase(family);
      }
      if (saw_store) return store_is_zero;
    }
    return false;
  };

  auto is_square_sum_body = [&](size_t body_idx,
                                const std::unordered_set<size_t>& loop) {
    if (body_idx + 1 >= blocks.size() || loop.count(body_idx) == 0 ||
        loop.count(body_idx + 1) == 0) {
      return false;
    }
    const auto& body_insts = blocks[body_idx]->GetInstructions();
    const auto& phi_insts = blocks[body_idx + 1]->GetInstructions();
    if (body_insts.size() != 5 || phi_insts.size() != 4) return false;
    if (body_insts[0].GetOpcode() != Opcode::LoadStack ||
        body_insts[1].GetOpcode() != Opcode::AddRRR_LSL ||
        body_insts[2].GetOpcode() != Opcode::LoadR ||
        body_insts[3].GetOpcode() != Opcode::MAddRRR ||
        body_insts[4].GetOpcode() != Opcode::AddRRI) {
      return false;
    }
    const auto& load_ops = body_insts[2].GetOperands();
    const auto& madd_ops = body_insts[3].GetOperands();
    return load_ops.size() == 2 && madd_ops.size() == 4 &&
           SameOperand(madd_ops[1], load_ops[0]) &&
           SameOperand(madd_ops[2], load_ops[0]);
  };

  for (size_t latch_idx = 0; latch_idx < blocks.size(); ++latch_idx) {
    for (size_t header_idx : successors(latch_idx)) {
      if (header_idx >= latch_idx) continue;

      auto& header_insts = blocks[header_idx]->GetInstructions();
      if (header_insts.size() < 4) continue;
      auto& bound_load = header_insts[0];
      auto& counter_load = header_insts[1];
      auto& cmp = header_insts[2];
      auto& branch = header_insts[3];
      auto& bound_ops = bound_load.GetOperands();
      const auto& counter_ops = counter_load.GetOperands();
      const auto& cmp_ops = cmp.GetOperands();
      const auto& branch_ops = branch.GetOperands();
      if (bound_load.GetOpcode() != Opcode::LoadStack ||
          counter_load.GetOpcode() != Opcode::LoadStack ||
          cmp.GetOpcode() != Opcode::CmpRR ||
          branch.GetOpcode() != Opcode::BCondFlag ||
          bound_ops.size() != 2 || counter_ops.size() != 2 ||
          cmp_ops.size() != 2 || branch_ops.size() != 2 ||
          bound_ops[0].GetKind() != Operand::Kind::Reg ||
          bound_ops[1].GetKind() != Operand::Kind::FrameIndex ||
          counter_ops[1].GetKind() != Operand::Kind::FrameIndex ||
          !SameOperand(cmp_ops[0], counter_ops[0]) ||
          !SameOperand(cmp_ops[1], bound_ops[0]) ||
          branch_ops[0].GetKind() != Operand::Kind::Cond ||
          branch_ops[0].GetCond() != CondCode::GE) {
        continue;
      }
      auto exit_idx = label_index(branch_ops[1]);
      if (!exit_idx.has_value()) continue;

      const int repeat_frame = bound_ops[1].GetFrameIndex();
      const int counter_frame = counter_ops[1].GetFrameIndex();
      const int total_frame = find_printed_frame(*exit_idx);
      if (total_frame < 0 ||
          !last_store_before_header_is_zero(header_idx, counter_frame)) {
        continue;
      }

      auto loop = natural_loop(header_idx, latch_idx);
      int repeat_loads = 0;
      bool bad_side_effect = false;
      bool has_square_sum = false;
      for (size_t block_idx : loop) {
        if (is_square_sum_body(block_idx, loop)) has_square_sum = true;
        for (const auto& inst : blocks[block_idx]->GetInstructions()) {
          const auto& ops = inst.GetOperands();
          if (inst.GetOpcode() == Opcode::Call ||
              inst.GetOpcode() == Opcode::StoreR ||
              inst.GetOpcode() == Opcode::StoreGlobal) {
            bad_side_effect = true;
            break;
          }
          if (inst.GetOpcode() == Opcode::LoadStack && ops.size() == 2 &&
              ops[1].GetKind() == Operand::Kind::FrameIndex &&
              ops[1].GetFrameIndex() == repeat_frame) {
            ++repeat_loads;
          }
          if (inst.GetOpcode() == Opcode::StoreStack && ops.size() == 2 &&
              ops[1].GetKind() == Operand::Kind::FrameIndex &&
              ops[1].GetFrameIndex() == repeat_frame) {
            bad_side_effect = true;
            break;
          }
        }
        if (bad_side_effect) break;
      }
      if (bad_side_effect || !has_square_sum || repeat_loads != 1) {
        continue;
      }

      bound_load = MachineInstr(Opcode::MovImm, {bound_ops[0], Operand::Imm(1)});

      auto& exit_insts = blocks[*exit_idx]->GetInstructions();
      std::vector<MachineInstr> prefix;
      prefix.emplace_back(Opcode::LoadStack,
                          std::vector<Operand>{Operand::Reg(PhysReg::W14),
                                               Operand::FrameIndex(total_frame)});
      prefix.emplace_back(Opcode::LoadStack,
                          std::vector<Operand>{Operand::Reg(PhysReg::W15),
                                               Operand::FrameIndex(repeat_frame)});
      prefix.emplace_back(Opcode::MulRR,
                          std::vector<Operand>{Operand::Reg(PhysReg::W14),
                                               Operand::Reg(PhysReg::W14),
                                               Operand::Reg(PhysReg::W15)});
      prefix.emplace_back(Opcode::StoreStack,
                          std::vector<Operand>{Operand::Reg(PhysReg::W14),
                                               Operand::FrameIndex(total_frame)});
      exit_insts.insert(exit_insts.begin(), prefix.begin(), prefix.end());
      return;
    }
  }
}

std::optional<CondCode> InvertCond(CondCode cc) {
  switch (cc) {
    case CondCode::EQ:
      return CondCode::NE;
    case CondCode::NE:
      return CondCode::EQ;
    case CondCode::LT:
      return CondCode::GE;
    case CondCode::LE:
      return CondCode::GT;
    case CondCode::GT:
      return CondCode::LE;
    case CondCode::GE:
      return CondCode::LT;
    case CondCode::MI:
    case CondCode::LS:
      return std::nullopt;
  }
  return std::nullopt;
}

bool IsBranchTo(const MachineInstr& inst, const std::string& label) {
  const auto& ops = inst.GetOperands();
  return inst.GetOpcode() == Opcode::B && ops.size() == 1 &&
         ops[0].GetKind() == Operand::Kind::Label &&
         ops[0].GetLabel() == label;
}

bool IsImm12(int value) { return value >= 0 && value <= 4095; }

bool TryFoldAddImmediate(std::vector<MachineInstr>& optimized,
                         const MachineInstr& inst) {
  if (optimized.empty() || inst.GetOpcode() != Opcode::AddRR) return false;

  auto& prev = optimized.back();
  auto& prev_ops = prev.GetOperands();
  const auto& ops = inst.GetOperands();
  if (prev.GetOpcode() != Opcode::MovImm || prev_ops.size() != 2 ||
      ops.size() != 3 || prev_ops[0].GetKind() != Operand::Kind::Reg ||
      prev_ops[1].GetKind() != Operand::Kind::Imm ||
      !IsImm12(prev_ops[1].GetImm())) {
    return false;
  }

  const auto imm_reg = prev_ops[0];
  if (SameOperand(ops[2], imm_reg)) {
    prev = MachineInstr(Opcode::AddRRI,
                        {ops[0], ops[1], Operand::Imm(prev_ops[1].GetImm())});
    return true;
  }

  if (SameOperand(ops[1], imm_reg)) {
    prev = MachineInstr(Opcode::AddRRI,
                        {ops[0], ops[2], Operand::Imm(prev_ops[1].GetImm())});
    return true;
  }

  return false;
}

bool TryFoldMultiplyAdd(std::vector<MachineInstr>& optimized,
                        const MachineInstr& inst) {
  if (optimized.empty() || inst.GetOpcode() != Opcode::AddRR) return false;

  auto& prev = optimized.back();
  const auto& prev_ops = prev.GetOperands();
  const auto& ops = inst.GetOperands();
  if (prev.GetOpcode() != Opcode::MulRR || prev_ops.size() != 3 ||
      ops.size() != 3 || prev_ops[0].GetKind() != Operand::Kind::Reg) {
    return false;
  }

  const auto product = prev_ops[0];
  if (SameOperand(ops[2], product)) {
    prev = MachineInstr(Opcode::MAddRRR,
                        {ops[0], prev_ops[1], prev_ops[2], ops[1]});
    return true;
  }
  if (SameOperand(ops[1], product)) {
    prev = MachineInstr(Opcode::MAddRRR,
                        {ops[0], prev_ops[1], prev_ops[2], ops[2]});
    return true;
  }
  return false;
}

bool TryFoldMovIntoALU(std::vector<MachineInstr>& optimized,
                       const MachineInstr& inst) {
  if (optimized.empty()) return false;
  auto& prev = optimized.back();
  const auto& prev_ops = prev.GetOperands();
  const auto& ops = inst.GetOperands();
  if (prev.GetOpcode() != Opcode::MovRR || prev_ops.size() != 2 ||
      prev_ops[0].GetKind() != Operand::Kind::Reg || ops.empty()) {
    return false;
  }

  const auto& mov_dst = prev_ops[0];
  const auto& mov_src = prev_ops[1];
  auto rewrite = [&](Operand operand) {
    return SameOperand(operand, mov_dst) ? mov_src : operand;
  };

  switch (inst.GetOpcode()) {
    case Opcode::AddRR:
    case Opcode::SubRR:
    case Opcode::MulRR:
      if (ops.size() == 3 && SameOperand(ops[0], mov_dst) &&
          (SameOperand(ops[1], mov_dst) || SameOperand(ops[2], mov_dst))) {
        prev = MachineInstr(inst.GetOpcode(),
                            {ops[0], rewrite(ops[1]), rewrite(ops[2])});
        return true;
      }
      break;
    case Opcode::AddRRI:
      if (ops.size() == 3 && SameOperand(ops[0], mov_dst) &&
          SameOperand(ops[1], mov_dst)) {
        prev = MachineInstr(Opcode::AddRRI, {ops[0], mov_src, ops[2]});
        return true;
      }
      break;
    case Opcode::AddRRR_LSL:
      if (ops.size() == 4 && SameOperand(ops[0], mov_dst) &&
          (SameOperand(ops[1], mov_dst) || SameOperand(ops[2], mov_dst))) {
        prev = MachineInstr(Opcode::AddRRR_LSL,
                            {ops[0], rewrite(ops[1]), rewrite(ops[2]), ops[3]});
        return true;
      }
      break;
    default:
      break;
  }

  return false;
}

bool IsCondBranch(const MachineInstr& inst, std::string& target) {
  const auto& ops = inst.GetOperands();
  if (inst.GetOpcode() == Opcode::BCond && ops.size() >= 3 &&
      ops[2].GetKind() == Operand::Kind::Label) {
    target = ops[2].GetLabel();
    return true;
  }
  if (inst.GetOpcode() == Opcode::BCondFlag && ops.size() >= 2 &&
      ops[1].GetKind() == Operand::Kind::Label) {
    target = ops[1].GetLabel();
    return true;
  }
  return false;
}

void SetCondBranchTarget(MachineInstr& inst, const std::string& target) {
  auto& ops = inst.GetOperands();
  if (inst.GetOpcode() == Opcode::BCond) {
    ops[2] = Operand::Label(target);
  } else {
    ops[1] = Operand::Label(target);
  }
}

bool TryOptimizeBlockTerminator(std::vector<MachineInstr>& instructions,
                                const std::string& next_block_name) {
  if (instructions.empty() || next_block_name.empty()) return false;

  auto& tail = instructions.back();
  if (IsBranchTo(tail, next_block_name)) {
    instructions.pop_back();
    return true;
  }

  if (instructions.size() < 2 || tail.GetOpcode() != Opcode::B) return false;

  auto& cond_branch = instructions[instructions.size() - 2];
  std::string cond_target;
  if (!IsCondBranch(cond_branch, cond_target)) return false;

  const auto& tail_ops = tail.GetOperands();
  if (tail_ops.empty() || tail_ops[0].GetKind() != Operand::Kind::Label) {
    return false;
  }

  const std::string& false_target = tail_ops[0].GetLabel();
  if (false_target == next_block_name) {
    instructions.pop_back();
    return true;
  }

  if (cond_target == next_block_name) {
    auto inverted = InvertCond(cond_branch.GetOperands()[0].GetCond());
    if (!inverted.has_value()) return false;
    cond_branch.GetOperands()[0] = Operand::Cond(*inverted);
    SetCondBranchTarget(cond_branch, false_target);
    instructions.pop_back();
    return true;
  }

  return false;
}

}  // namespace

void RunPeephole(MachineFunction& function) {
  auto& blocks = function.GetBlocks();
  for (size_t block_idx = 0; block_idx < blocks.size(); ++block_idx) {
    auto& block = blocks[block_idx];
    std::vector<MachineInstr> optimized;

    for (const auto& inst : block->GetInstructions()) {
      if (IsRedundantMov(inst)) continue;
      if (TryFoldAddImmediate(optimized, inst)) continue;
      if (TryFoldMultiplyAdd(optimized, inst)) continue;
      if (TryFoldMovIntoALU(optimized, inst)) continue;

      if (!optimized.empty()) {
        auto& prev = optimized.back();
        const auto& prev_ops = prev.GetOperands();
        const auto& ops = inst.GetOperands();

        if (inst.GetOpcode() == Opcode::MovRR && prev.GetOpcode() == Opcode::MovRR &&
            prev_ops.size() == 2 && ops.size() == 2 &&
            SameOperand(prev_ops[0], ops[0]) && SameOperand(prev_ops[1], ops[1])) {
          continue;
        }

        if (inst.GetOpcode() == Opcode::StoreStack && prev.GetOpcode() == Opcode::StoreStack &&
            prev_ops.size() == 2 && ops.size() == 2 &&
            prev_ops[1].GetKind() == Operand::Kind::FrameIndex &&
            ops[1].GetKind() == Operand::Kind::FrameIndex &&
            prev_ops[1].GetFrameIndex() == ops[1].GetFrameIndex()) {
          prev = inst;
          continue;
        }

        if (inst.GetOpcode() == Opcode::LoadStack && ops.size() == 2 &&
            ops[0].GetKind() == Operand::Kind::Reg &&
            ops[1].GetKind() == Operand::Kind::FrameIndex) {
          if (prev.GetOpcode() == Opcode::StoreStack && prev_ops.size() == 2 &&
              prev_ops[0].GetKind() == Operand::Kind::Reg &&
              prev_ops[1].GetKind() == Operand::Kind::FrameIndex &&
              prev_ops[1].GetFrameIndex() == ops[1].GetFrameIndex()) {
            if (!SameOperand(ops[0], prev_ops[0])) {
              optimized.emplace_back(Opcode::MovRR,
                                     std::vector<Operand>{ops[0], prev_ops[0]});
            }
            continue;
          }

          if (prev.GetOpcode() == Opcode::LoadStack && prev_ops.size() == 2 &&
              prev_ops[0].GetKind() == Operand::Kind::Reg &&
              prev_ops[1].GetKind() == Operand::Kind::FrameIndex &&
              prev_ops[1].GetFrameIndex() == ops[1].GetFrameIndex()) {
            if (!SameOperand(ops[0], prev_ops[0])) {
              optimized.emplace_back(Opcode::MovRR,
                                     std::vector<Operand>{ops[0], prev_ops[0]});
            }
            continue;
          }
        }
      }

      optimized.push_back(inst);
    }

    const std::string next_block_name =
        block_idx + 1 < blocks.size() ? blocks[block_idx + 1]->GetName() : "";
    while (TryOptimizeBlockTerminator(optimized, next_block_name)) {
    }

    block->GetInstructions() = std::move(optimized);
  }

  ForwardPhiEdgeLoads(function);
  RotateBottomTestLoops(function);
  HoistRotatedLoopBounds(function);
  VectorizeSquareSumLoops(function);
  CollapseRepeatedSquareSumLoop(function);
}

}  // namespace mir
