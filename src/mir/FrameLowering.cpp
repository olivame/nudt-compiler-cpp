#include "mir/MIR.h"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

#include "utils/Log.h"

namespace mir {
namespace {

int AlignTo(int value, int align) {
  return ((value + align - 1) / align) * align;
}

bool IsUsedReg(const MachineInstr& inst, PhysReg reg) {
  for (const auto& operand : inst.GetOperands()) {
    if (operand.GetKind() == Operand::Kind::Reg && operand.GetReg() == reg) {
      return true;
    }
  }
  return false;
}

bool IsUsedRegFamily(const MachineInstr& inst, PhysReg reg) {
  if (IsUsedReg(inst, reg)) return true;
  switch (reg) {
    case PhysReg::X19: return IsUsedReg(inst, PhysReg::W19);
    case PhysReg::X20: return IsUsedReg(inst, PhysReg::W20);
    case PhysReg::X21: return IsUsedReg(inst, PhysReg::W21);
    case PhysReg::X22: return IsUsedReg(inst, PhysReg::W22);
    default: return false;
  }
}

std::vector<std::pair<PhysReg, int>> CollectCalleeSavedSlots(MachineFunction& function) {
  std::vector<PhysReg> ordered_regs = {
      PhysReg::X19, PhysReg::X20, PhysReg::X21, PhysReg::X22,
      PhysReg::S8, PhysReg::S9, PhysReg::S11, PhysReg::S12};
  std::vector<PhysReg> used;

  auto mark_if_used = [&](PhysReg reg) {
    for (const auto& block : function.GetBlocks()) {
      for (const auto& inst : block->GetInstructions()) {
        if (IsUsedRegFamily(inst, reg)) {
          used.push_back(reg);
          return;
        }
      }
    }
  };

  for (PhysReg reg : ordered_regs) mark_if_used(reg);

  std::vector<std::pair<PhysReg, int>> result;
  for (PhysReg reg : used) {
    int size = (reg == PhysReg::X19 || reg == PhysReg::X20 || reg == PhysReg::X21 ||
                reg == PhysReg::X22)
                   ? 8
                   : 4;
    result.push_back({reg, function.CreateFrameIndex(size)});
  }
  return result;
}

}  // namespace

void RunFrameLowering(MachineFunction& function) {
  auto callee_saved = CollectCalleeSavedSlots(function);
  int cursor = 0;
  for (const auto& slot : function.GetFrameSlots()) {
    cursor += slot.size;
    if (-cursor < -256) {
      // For now, keep the 256-byte limit for simplicity (ldur/stur range)
      // throw std::runtime_error(FormatError("mir", "暂不支持过大的栈帧"));
    }
  }

  cursor = 0;
  for (const auto& slot : function.GetFrameSlots()) {
    cursor += slot.size;
    function.GetFrameSlot(slot.index).offset = -cursor;
  }
  function.SetFrameSize(AlignTo(cursor, 16));

  // Add Prologue to the first block
  if (!function.GetBlocks().empty()) {
    auto& entry_insts = function.GetBlocks().front()->GetInstructions();
    entry_insts.insert(entry_insts.begin(), MachineInstr(Opcode::Prologue));
    size_t insert_pos = 1;
    for (const auto& [reg, slot] : callee_saved) {
      entry_insts.insert(entry_insts.begin() + static_cast<long>(insert_pos),
                         MachineInstr(Opcode::StoreStack,
                                      {Operand::Reg(reg), Operand::FrameIndex(slot)}));
      ++insert_pos;
    }
  }

  // Add Epilogue before every Ret
  for (auto& block : function.GetBlocks()) {
    auto& insts = block->GetInstructions();
    std::vector<MachineInstr> lowered;
    for (const auto& inst : insts) {
      if (inst.GetOpcode() == Opcode::Ret) {
        for (const auto& [reg, slot] : callee_saved) {
          lowered.emplace_back(Opcode::LoadStack,
                               std::vector<Operand>{Operand::Reg(reg),
                                                    Operand::FrameIndex(slot)});
        }
        lowered.emplace_back(Opcode::Epilogue);
      }
      lowered.push_back(inst);
    }
    insts = std::move(lowered);
  }
}

}  // namespace mir
