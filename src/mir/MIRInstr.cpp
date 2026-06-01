#include "mir/MIR.h"

#include <utility>

namespace mir {

Operand::Operand(Kind kind, PhysReg reg, int imm, std::string label)
    : kind_(kind), reg_(reg), imm_(imm), label_(std::move(label)) {}

Operand Operand::Reg(PhysReg reg) { return Operand(Kind::Reg, reg, 0); }

Operand Operand::VReg(int id) {
  return Operand(Kind::VReg, PhysReg::WZR, id);
}

Operand Operand::Imm(int value) {
  return Operand(Kind::Imm, PhysReg::WZR, value);
}

Operand Operand::FrameIndex(int index) {
  return Operand(Kind::FrameIndex, PhysReg::WZR, index);
}

Operand Operand::Label(const std::string& name) {
  return Operand(Kind::Label, PhysReg::WZR, 0, name);
}

Operand Operand::Global(const std::string& name) {
  return Operand(Kind::Global, PhysReg::WZR, 0, name);
}

Operand Operand::Cond(CondCode cc) {
  return Operand(Kind::Cond, PhysReg::WZR, static_cast<int>(cc));
}

MachineInstr::MachineInstr(Opcode opcode, std::vector<Operand> operands)
    : opcode_(opcode), operands_(std::move(operands)) {}

}  // namespace mir
