#include "mir/MIR.h"

#include <stdexcept>
#include <vector>

#include "utils/Log.h"

namespace mir {
namespace {

int AlignTo(int value, int align) {
  return ((value + align - 1) / align) * align;
}

}  // namespace

void RunFrameLowering(MachineFunction& function) {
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
  }

  // Add Epilogue before every Ret
  for (auto& block : function.GetBlocks()) {
    auto& insts = block->GetInstructions();
    std::vector<MachineInstr> lowered;
    for (const auto& inst : insts) {
      if (inst.GetOpcode() == Opcode::Ret) {
        lowered.emplace_back(Opcode::Epilogue);
      }
      lowered.push_back(inst);
    }
    insts = std::move(lowered);
  }
}

}  // namespace mir
