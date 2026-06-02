#include "mir/MIR.h"

#include <algorithm>
#include <limits>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "utils/Log.h"

namespace mir {
namespace {

struct Interval {
  int vreg = -1;
  RegClass reg_class = RegClass::GPR32;
  int start = std::numeric_limits<int>::max();
  int end = -1;
  bool crosses_call = false;
  std::unordered_set<int> touched_blocks;
};

struct Allocation {
  bool spilled = false;
  int phys_slot = -1;
  int frame_index = -1;
};

bool IsGPR(RegClass reg_class) { return reg_class != RegClass::FPR32; }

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
  throw std::runtime_error(FormatError("mir", "未知物理寄存器"));
}

PhysReg SlotToReg(int slot, RegClass reg_class) {
  switch (slot) {
    case 0: return reg_class == RegClass::GPR64 ? PhysReg::X8 : PhysReg::W8;
    case 1: return reg_class == RegClass::GPR64 ? PhysReg::X9 : PhysReg::W9;
    case 2: return reg_class == RegClass::GPR64 ? PhysReg::X12 : PhysReg::W12;
    case 3: return reg_class == RegClass::GPR64 ? PhysReg::X13 : PhysReg::W13;
    case 4: return reg_class == RegClass::GPR64 ? PhysReg::X19 : PhysReg::W19;
    case 5: return reg_class == RegClass::GPR64 ? PhysReg::X20 : PhysReg::W20;
    case 6: return reg_class == RegClass::GPR64 ? PhysReg::X21 : PhysReg::W21;
    case 7: return reg_class == RegClass::GPR64 ? PhysReg::X22 : PhysReg::W22;
    default:
      throw std::runtime_error(FormatError("mir", "非法寄存器槽编号"));
  }
}

std::vector<int> AllSlotsForClass(RegClass reg_class) {
  if (reg_class == RegClass::FPR32) return {100, 101, 102, 103};
  return {0, 1, 2, 3, 4, 5, 6, 7};
}

PhysReg FPRSlotToReg(int slot) {
  switch (slot) {
    case 100: return PhysReg::S8;
    case 101: return PhysReg::S9;
    case 102: return PhysReg::S11;
    case 103: return PhysReg::S12;
    default:
      throw std::runtime_error(FormatError("mir", "非法浮点寄存器槽编号"));
  }
}

PhysReg AllocatedReg(int slot, RegClass reg_class) {
  return reg_class == RegClass::FPR32 ? FPRSlotToReg(slot)
                                      : SlotToReg(slot, reg_class);
}

int SpillSlotSize(RegClass reg_class) {
  return reg_class == RegClass::GPR64 ? 8 : 4;
}

std::vector<int> AllowedSlotsForInterval(const Interval& interval) {
  if (interval.reg_class == RegClass::FPR32) {
    return {100, 101, 102, 103};
  }
  if (interval.crosses_call) {
    return {4, 5, 6, 7};
  }
  return {0, 1, 2, 3, 4, 5, 6, 7};
}

std::vector<int> GetUseIndices(Opcode opcode) {
  switch (opcode) {
    case Opcode::MovRR: return {1};
    case Opcode::PhiCopy: return {1};
    case Opcode::StoreStack: return {0};
    case Opcode::StoreGlobal: return {0};
    case Opcode::AddRR: return {1, 2};
    case Opcode::AddRRI: return {1};
    case Opcode::AddRRR_LSL: return {1, 2};
    case Opcode::SubRR: return {1, 2};
    case Opcode::MulRR: return {1, 2};
    case Opcode::MAddRRR: return {1, 2, 3};
    case Opcode::AsrRRI: return {1};
    case Opcode::AndRRI: return {1};
    case Opcode::SDivRR: return {1, 2};
    case Opcode::MSubRRR: return {1, 2, 3};
    case Opcode::CmpImm: return {0};
    case Opcode::Sxtw: return {1};
    case Opcode::NegR: return {1};
    case Opcode::CmpRR: return {0, 1};
    case Opcode::FAdd: return {1, 2};
    case Opcode::FSub: return {1, 2};
    case Opcode::FMUL: return {1, 2};
    case Opcode::FDiv: return {1, 2};
    case Opcode::FNeg: return {1};
    case Opcode::FCmp: return {0, 1};
    case Opcode::FCvtSI2FP: return {1};
    case Opcode::FCvtFP2SI: return {1};
    case Opcode::LoadR: return {1};
    case Opcode::StoreR: return {0, 1};
    case Opcode::BCond: return {1};
    default: return {};
  }
}

std::vector<int> GetDefIndices(Opcode opcode) {
  switch (opcode) {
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
      return {0};
    default:
      return {};
  }
}

void TouchInterval(std::vector<Interval>& intervals, int vreg, int pos) {
  auto& interval = intervals.at(vreg);
  interval.start = std::min(interval.start, pos);
  interval.end = std::max(interval.end, pos);
}

struct BlockLayoutInfo {
  int index = -1;
  int start_pos = -1;
  int end_pos = -1;
  bool has_call = false;
};

bool IsPhiEdgeBlock(const MachineBasicBlock& block) {
  return block.GetName().find(".phi") != std::string::npos;
}

std::vector<Interval> BuildIntervals(const MachineFunction& function) {
  std::vector<Interval> intervals(function.GetVRegs().size());
  for (const auto& info : function.GetVRegs()) {
    intervals.at(info.id).vreg = info.id;
    intervals.at(info.id).reg_class = info.reg_class;
  }

  std::vector<int> call_positions;
  std::vector<BlockLayoutInfo> blocks(function.GetBlocks().size());
  std::unordered_map<std::string, int> block_index_by_name;
  for (size_t i = 0; i < function.GetBlocks().size(); ++i) {
    blocks[i].index = static_cast<int>(i);
    block_index_by_name.emplace(function.GetBlocks()[i]->GetName(), static_cast<int>(i));
  }

  int pos = 0;
  for (size_t block_idx = 0; block_idx < function.GetBlocks().size(); ++block_idx) {
    const auto& block = function.GetBlocks()[block_idx];
    blocks[block_idx].start_pos = pos;
    for (const auto& inst : block->GetInstructions()) {
      if (inst.GetOpcode() == Opcode::Call) {
        call_positions.push_back(pos);
        blocks[block_idx].has_call = true;
      }
      ++pos;
    }
    blocks[block_idx].end_pos = pos - 1;
  }

  pos = 0;
  for (size_t block_idx = 0; block_idx < function.GetBlocks().size(); ++block_idx) {
    const auto& block = function.GetBlocks()[block_idx];
    int phi_target_idx = -1;
    int phi_target_pos = pos;
    if (IsPhiEdgeBlock(*block) && !block->GetInstructions().empty()) {
      const auto& tail = block->GetInstructions().back();
      if (tail.GetOpcode() == Opcode::B && !tail.GetOperands().empty() &&
          tail.GetOperands()[0].GetKind() == Operand::Kind::Label) {
        auto it = block_index_by_name.find(tail.GetOperands()[0].GetLabel());
        if (it != block_index_by_name.end()) {
          phi_target_idx = it->second;
          phi_target_pos = blocks[phi_target_idx].start_pos;
        }
      }
    }

    for (const auto& inst : block->GetInstructions()) {
      for (int idx : GetUseIndices(inst.GetOpcode())) {
        if (idx >= static_cast<int>(inst.GetOperands().size())) continue;
        const auto& operand = inst.GetOperands().at(idx);
        if (operand.GetKind() == Operand::Kind::VReg) {
          TouchInterval(intervals, operand.GetVReg(), pos);
          intervals.at(operand.GetVReg()).touched_blocks.insert(static_cast<int>(block_idx));
        }
      }
      for (int idx : GetDefIndices(inst.GetOpcode())) {
        if (idx >= static_cast<int>(inst.GetOperands().size())) continue;
        const auto& operand = inst.GetOperands().at(idx);
        if (operand.GetKind() == Operand::Kind::VReg) {
          if (inst.GetOpcode() == Opcode::PhiCopy && phi_target_idx >= 0) {
            TouchInterval(intervals, operand.GetVReg(), phi_target_pos);
            TouchInterval(intervals, operand.GetVReg(), blocks[block_idx].end_pos);
            intervals.at(operand.GetVReg()).touched_blocks.insert(phi_target_idx);
            intervals.at(operand.GetVReg()).touched_blocks.insert(
                static_cast<int>(block_idx));
          } else {
            TouchInterval(intervals, operand.GetVReg(), pos);
            intervals.at(operand.GetVReg()).touched_blocks.insert(
                static_cast<int>(block_idx));
          }
        }
      }
      ++pos;
    }
  }

  for (auto& interval : intervals) {
    if (interval.end < 0) continue;
    for (int call_pos : call_positions) {
      if (interval.start <= call_pos && call_pos < interval.end) {
        interval.crosses_call = true;
        break;
      }
    }
  }

  // Linear order misses caller-saved clobbers across loop iterations.
  // Conservatively treat values defined before a loop header and used in a
  // loop containing calls as call-crossing.
  for (size_t block_idx = 0; block_idx < function.GetBlocks().size(); ++block_idx) {
    const auto& block = function.GetBlocks()[block_idx];
    for (const auto& inst : block->GetInstructions()) {
      auto scan_target = [&](const Operand& operand) {
        if (operand.GetKind() != Operand::Kind::Label) return;
        auto it = block_index_by_name.find(operand.GetLabel());
        if (it == block_index_by_name.end()) return;
        const int target_idx = it->second;
        const int tail_idx = static_cast<int>(block_idx);
        if (target_idx >= tail_idx) return;

        bool loop_has_call = false;
        for (int i = target_idx; i <= tail_idx; ++i) {
          if (blocks[i].has_call) {
            loop_has_call = true;
            break;
          }
        }

        const int header_start = blocks[target_idx].start_pos;
        const int loop_end = blocks[tail_idx].end_pos;
        for (auto& interval : intervals) {
          if (interval.end < 0 || interval.start >= header_start) continue;
          bool used_in_loop = false;
          for (int i = target_idx; i <= tail_idx; ++i) {
            if (interval.touched_blocks.count(i) != 0) {
              used_in_loop = true;
              break;
            }
          }
          if (!used_in_loop) continue;
          interval.end = std::max(interval.end, loop_end);
          if (loop_has_call) interval.crosses_call = true;
        }
      };

      if (inst.GetOpcode() == Opcode::B && !inst.GetOperands().empty()) {
        scan_target(inst.GetOperands().front());
      } else if (inst.GetOpcode() == Opcode::BCond &&
                 inst.GetOperands().size() >= 3) {
        scan_target(inst.GetOperands()[2]);
      } else if (inst.GetOpcode() == Opcode::BCondFlag &&
                 inst.GetOperands().size() >= 2) {
        scan_target(inst.GetOperands()[1]);
      }
    }
  }
  return intervals;
}

void EnsureSpillSlot(MachineFunction& function, Allocation& allocation,
                     RegClass reg_class) {
  if (allocation.frame_index >= 0) return;
  allocation.spilled = true;
  allocation.phys_slot = -1;
  allocation.frame_index = function.CreateFrameIndex(SpillSlotSize(reg_class));
}

void AllocateClass(MachineFunction& function,
                   const std::vector<Interval*>& intervals,
                   std::vector<Allocation>& allocations) {
  if (intervals.empty()) return;

  std::vector<Interval*> ordered = intervals;
  std::sort(ordered.begin(), ordered.end(),
            [](const Interval* lhs, const Interval* rhs) {
              if (lhs->start != rhs->start) return lhs->start < rhs->start;
              return lhs->vreg < rhs->vreg;
            });

  std::vector<int> free_slots = AllSlotsForClass(ordered.front()->reg_class);
  std::vector<Interval*> active;

  auto expire = [&](int start) {
    std::vector<Interval*> next_active;
    for (auto* interval : active) {
      if (interval->end < start) {
        int slot = allocations.at(interval->vreg).phys_slot;
        if (slot >= 0) free_slots.push_back(slot);
      } else {
        next_active.push_back(interval);
      }
    }
    active = std::move(next_active);
    std::sort(free_slots.begin(), free_slots.end());
  };

  auto spill_current = [&](Interval* interval) {
    EnsureSpillSlot(function, allocations.at(interval->vreg), interval->reg_class);
  };

  for (auto* interval : ordered) {
    expire(interval->start);

    const auto allowed_slots = AllowedSlotsForInterval(*interval);
    auto find_free_slot = [&]() -> int {
      for (int slot : allowed_slots) {
        if (std::find(free_slots.begin(), free_slots.end(), slot) != free_slots.end()) {
          return slot;
        }
      }
      return -1;
    };

    int free_slot = find_free_slot();
    if (free_slot >= 0) {
      free_slots.erase(std::find(free_slots.begin(), free_slots.end(), free_slot));
      int slot = free_slot;
      allocations.at(interval->vreg) = Allocation{false, slot, -1};
      active.push_back(interval);
      continue;
    }

    auto it = active.end();
    for (auto cur = active.begin(); cur != active.end(); ++cur) {
      int slot = allocations.at((*cur)->vreg).phys_slot;
      if (std::find(allowed_slots.begin(), allowed_slots.end(), slot) == allowed_slots.end()) {
        continue;
      }
      if (it == active.end() || (*it)->end < (*cur)->end) {
        it = cur;
      }
    }
    if (it == active.end() || (*it)->end <= interval->end) {
      spill_current(interval);
      continue;
    }

    Interval* victim = *it;
    int slot = allocations.at(victim->vreg).phys_slot;
    EnsureSpillSlot(function, allocations.at(victim->vreg), victim->reg_class);
    allocations.at(interval->vreg) = Allocation{false, slot, -1};
    *it = interval;
  }
}

PhysReg ChooseScratch(RegClass reg_class, const std::set<int>& used_families) {
  std::vector<PhysReg> candidates;
  if (reg_class == RegClass::FPR32) {
    candidates = {PhysReg::S13, PhysReg::S14, PhysReg::S15, PhysReg::S10};
  } else if (reg_class == RegClass::GPR64) {
    candidates = {PhysReg::X14, PhysReg::X15, PhysReg::X10, PhysReg::X11};
  } else {
    candidates = {PhysReg::W14, PhysReg::W15, PhysReg::W10, PhysReg::W11};
  }

  for (PhysReg reg : candidates) {
    if (!used_families.count(RegFamily(reg))) return reg;
  }
  throw std::runtime_error(FormatError("mir", "spill 重写阶段可用临时寄存器不足"));
}

std::set<int> CollectUsedFamilies(const std::vector<Operand>& operands) {
  std::set<int> families;
  for (const auto& operand : operands) {
    if (operand.GetKind() == Operand::Kind::Reg) {
      families.insert(RegFamily(operand.GetReg()));
    }
  }
  return families;
}

void RewriteOperands(MachineFunction& function,
                     std::vector<Allocation>& allocations) {
  for (auto& block : function.GetBlocks()) {
    std::vector<MachineInstr> rewritten;
    for (const auto& inst : block->GetInstructions()) {
      std::vector<Operand> ops = inst.GetOperands();
      std::vector<MachineInstr> before;
      std::vector<MachineInstr> after;
      std::set<int> used_families = CollectUsedFamilies(ops);
      std::unordered_map<int, PhysReg> reloaded_uses;

      for (int idx : GetUseIndices(inst.GetOpcode())) {
        if (idx >= static_cast<int>(ops.size())) continue;
        auto& operand = ops.at(idx);
        if (operand.GetKind() != Operand::Kind::VReg) continue;

        int vreg = operand.GetVReg();
        const auto& vreg_info = function.GetVRegInfo(vreg);
        const auto& alloc = allocations.at(vreg);
        if (!alloc.spilled) {
          PhysReg reg = AllocatedReg(alloc.phys_slot, vreg_info.reg_class);
          operand = Operand::Reg(reg);
          used_families.insert(RegFamily(reg));
          continue;
        }

        auto it = reloaded_uses.find(vreg);
        if (it == reloaded_uses.end()) {
          PhysReg scratch = ChooseScratch(vreg_info.reg_class, used_families);
          used_families.insert(RegFamily(scratch));
          before.emplace_back(Opcode::LoadStack,
                              std::vector<Operand>{Operand::Reg(scratch),
                                                   Operand::FrameIndex(alloc.frame_index)});
          it = reloaded_uses.emplace(vreg, scratch).first;
        }
        operand = Operand::Reg(it->second);
      }

      if (inst.GetOpcode() == Opcode::PhiCopy) {
        if (!ops.empty() && ops[0].GetKind() == Operand::Kind::VReg) {
          int vreg = ops[0].GetVReg();
          const auto& vreg_info = function.GetVRegInfo(vreg);
          const auto& alloc = allocations.at(vreg);
          if (alloc.spilled) {
            if (ops.size() < 2 || ops[1].GetKind() != Operand::Kind::Reg) {
              throw std::runtime_error(
                  FormatError("mir", "PhiCopy spill 重写缺少可用源寄存器"));
            }
            rewritten.insert(rewritten.end(), before.begin(), before.end());
            rewritten.emplace_back(
                Opcode::StoreStack,
                std::vector<Operand>{ops[1], Operand::FrameIndex(alloc.frame_index)});
            continue;
          }
          PhysReg reg = AllocatedReg(alloc.phys_slot, vreg_info.reg_class);
          ops[0] = Operand::Reg(reg);
          used_families.insert(RegFamily(reg));
        }

        for (const auto& operand : ops) {
          if (operand.GetKind() == Operand::Kind::VReg) {
            throw std::runtime_error(FormatError("mir", "PhiCopy 重写后仍存在虚拟寄存器"));
          }
        }

        rewritten.insert(rewritten.end(), before.begin(), before.end());
        rewritten.emplace_back(inst.GetOpcode(), std::move(ops));
        continue;
      }

      for (int idx : GetDefIndices(inst.GetOpcode())) {
        if (idx >= static_cast<int>(ops.size())) continue;
        auto& operand = ops.at(idx);
        if (operand.GetKind() != Operand::Kind::VReg) continue;

        int vreg = operand.GetVReg();
        const auto& vreg_info = function.GetVRegInfo(vreg);
        const auto& alloc = allocations.at(vreg);
        if (!alloc.spilled) {
          PhysReg reg = AllocatedReg(alloc.phys_slot, vreg_info.reg_class);
          operand = Operand::Reg(reg);
          used_families.insert(RegFamily(reg));
          continue;
        }

        PhysReg scratch = ChooseScratch(vreg_info.reg_class, used_families);
        used_families.insert(RegFamily(scratch));
        operand = Operand::Reg(scratch);
        after.emplace_back(Opcode::StoreStack,
                           std::vector<Operand>{Operand::Reg(scratch),
                                                Operand::FrameIndex(alloc.frame_index)});
      }

      for (const auto& operand : ops) {
        if (operand.GetKind() == Operand::Kind::VReg) {
          throw std::runtime_error(FormatError("mir", "寄存器分配后仍存在虚拟寄存器"));
        }
      }

      rewritten.insert(rewritten.end(), before.begin(), before.end());
      rewritten.emplace_back(inst.GetOpcode(), std::move(ops));
      rewritten.insert(rewritten.end(), after.begin(), after.end());
    }
    block->GetInstructions() = std::move(rewritten);
  }
}

}  // namespace

void RunRegAlloc(MachineFunction& function) {
  auto intervals = BuildIntervals(function);
  std::vector<Allocation> allocations(function.GetVRegs().size());

  std::vector<Interval*> gpr_intervals;
  std::vector<Interval*> fpr_intervals;
  for (auto& interval : intervals) {
    if (interval.end < 0) continue;
    if (IsGPR(interval.reg_class)) {
      gpr_intervals.push_back(&interval);
    } else {
      fpr_intervals.push_back(&interval);
    }
  }

  AllocateClass(function, gpr_intervals, allocations);
  AllocateClass(function, fpr_intervals, allocations);
  RewriteOperands(function, allocations);
}

}  // namespace mir
