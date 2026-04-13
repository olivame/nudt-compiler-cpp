#include "mir/MIR.h"

#include <stdexcept>

#include "utils/Log.h"

namespace mir {
namespace {

bool IsAllowedReg(PhysReg reg) {
  return true; // All registers are allowed for now as we are not doing allocation
}

}  // namespace

void RunRegAlloc(MachineFunction& function) {
  for (auto& block : function.GetBlocks()) {
    for (const auto& inst : block->GetInstructions()) {
      for (const auto& operand : inst.GetOperands()) {
        if (operand.GetKind() == Operand::Kind::Reg &&
            !IsAllowedReg(operand.GetReg())) {
          throw std::runtime_error(FormatError("mir", "寄存器分配失败"));
        }
      }
    }
  }
}

}  // namespace mir
