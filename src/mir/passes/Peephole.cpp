#include "mir/MIR.h"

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
  return inst.GetOpcode() == Opcode::MovRR && ops.size() == 2 &&
         SameOperand(ops[0], ops[1]);
}

}  // namespace

void RunPeephole(MachineFunction& function) {
  for (auto& block : function.GetBlocks()) {
    std::vector<MachineInstr> optimized;

    for (const auto& inst : block->GetInstructions()) {
      if (IsRedundantMov(inst)) continue;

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

    block->GetInstructions() = std::move(optimized);
  }
}

}  // namespace mir
