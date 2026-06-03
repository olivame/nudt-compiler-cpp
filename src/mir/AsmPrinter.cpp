#include "mir/MIR.h"

#include <ostream>
#include <stdexcept>
#include <string>

#include "utils/Log.h"

namespace mir {
namespace {

const FrameSlot& GetFrameSlot(const MachineFunction& function,
                              const Operand& operand) {
  if (operand.GetKind() != Operand::Kind::FrameIndex) {
    throw std::runtime_error(FormatError("mir", "期望 FrameIndex 操作数"));
  }
  return function.GetFrameSlot(operand.GetFrameIndex());
}

void PrintMovImm(std::ostream& os, PhysReg reg, int imm) {
  const char* reg_name = PhysRegName(reg);
  if (imm >= -32768 && imm <= 65535) {
    os << "  mov " << reg_name << ", #" << imm << "\n";
  } else {
    uint32_t uimm = static_cast<uint32_t>(imm);
    os << "  mov " << reg_name << ", #" << (uimm & 0xFFFF) << "\n";
    os << "  movk " << reg_name << ", #" << ((uimm >> 16) & 0xFFFF) << ", lsl #16\n";
  }
}

void EmitAddrWithImm(std::ostream& os, PhysReg dst, PhysReg base, int offset) {
  const char* dst_name = PhysRegName(dst);
  const char* base_name = PhysRegName(base);

  if (offset == 0) {
    if (dst != base) {
      os << "  mov " << dst_name << ", " << base_name << "\n";
    }
    return;
  }

  const bool is_neg = offset < 0;
  int abs_offset = is_neg ? -offset : offset;
  const char* op = is_neg ? "sub" : "add";
  const int hi = abs_offset >> 12;
  const int lo = abs_offset & 0xFFF;

  bool has_dst = false;
  if (hi > 0) {
    os << "  " << op << " " << dst_name << ", " << base_name << ", #" << hi
       << ", lsl #12\n";
    has_dst = true;
  }
  if (lo > 0) {
    os << "  " << op << " " << (has_dst ? dst_name : dst_name) << ", "
       << (has_dst ? dst_name : base_name) << ", #" << lo << "\n";
    has_dst = true;
  }
  if (!has_dst && dst != base) {
    os << "  mov " << dst_name << ", " << base_name << "\n";
  }
}

struct FrameBaseChoice {
  PhysReg base = PhysReg::X29;
  int offset = 0;
  bool use_direct = false;
};

FrameBaseChoice ChooseFrameBase(const MachineFunction& function, int fp_offset) {
  FrameBaseChoice choice;
  choice.base = PhysReg::X29;
  choice.offset = fp_offset;
  choice.use_direct = (fp_offset >= -256 && fp_offset <= 255);

  const int sp_offset = function.GetFrameSize() + fp_offset;
  if (sp_offset >= 0 && sp_offset <= 4095) {
    return FrameBaseChoice{PhysReg::SP, sp_offset, true};
  }

  if (sp_offset >= 0 && std::abs(sp_offset) < std::abs(fp_offset)) {
    return FrameBaseChoice{PhysReg::SP, sp_offset, false};
  }
  return choice;
}

void PrintStackAccess(std::ostream& os, const MachineFunction& function,
                      const char* mnemonic, PhysReg reg, int fp_offset) {
  const auto choice = ChooseFrameBase(function, fp_offset);
  const int access_size = PhysRegName(reg)[0] == 'x' ? 8 : 4;
  if (choice.use_direct) {
    if (choice.base == PhysReg::SP) {
      if (choice.offset >= 0 && choice.offset % access_size == 0) {
        os << "  " << (mnemonic[0] == 'l' ? "ldr" : "str") << " "
           << PhysRegName(reg) << ", [sp, #" << choice.offset << "]\n";
        return;
      }
    } else {
      os << "  " << mnemonic << " " << PhysRegName(reg) << ", [x29, #"
         << choice.offset << "]\n";
      return;
    }
  }

  EmitAddrWithImm(os, PhysReg::X16, choice.base, choice.offset);
  if (mnemonic[0] == 'l') {
    os << "  ldr " << PhysRegName(reg) << ", [x16]\n";
  } else {
    os << "  str " << PhysRegName(reg) << ", [x16]\n";
  }
}

const char* CondCodeName(CondCode cc) {
  switch (cc) {
    case CondCode::EQ: return "eq";
    case CondCode::NE: return "ne";
    case CondCode::LT: return "lt";
    case CondCode::LE: return "le";
    case CondCode::GT: return "gt";
    case CondCode::GE: return "ge";
    case CondCode::MI: return "mi";
    case CondCode::LS: return "ls";
  }
  return "??";
}

const char* VecLaneName(PhysReg reg) {
  switch (reg) {
    case PhysReg::S0: return "v0.s[0]";
    case PhysReg::S1: return "v1.s[0]";
    case PhysReg::S2: return "v2.s[0]";
    case PhysReg::S3: return "v3.s[0]";
    case PhysReg::S4: return "v4.s[0]";
    case PhysReg::S5: return "v5.s[0]";
    case PhysReg::S6: return "v6.s[0]";
    case PhysReg::S7: return "v7.s[0]";
    case PhysReg::S8: return "v8.s[0]";
    case PhysReg::S9: return "v9.s[0]";
    case PhysReg::S10: return "v10.s[0]";
    case PhysReg::S11: return "v11.s[0]";
    case PhysReg::S12: return "v12.s[0]";
    case PhysReg::S13: return "v13.s[0]";
    case PhysReg::S14: return "v14.s[0]";
    case PhysReg::S15: return "v15.s[0]";
    default:
      throw std::runtime_error(FormatError("mir", "期望浮点标量寄存器"));
  }
}

}  // namespace

void PrintAsm(const MachineModule& module, std::ostream& os) {
  // Print global variables
  if (!module.GetGlobals().empty()) {
    os << ".data\n";
    for (const auto& gv : module.GetGlobals()) {
      os << ".global " << gv.name << "\n";
      os << ".align 4\n";
      os << gv.name << ":\n";
      if (gv.size > 4 || gv.init_value == 0) {
        os << "  .zero " << gv.size << "\n";
      } else {
        os << "  .word " << gv.init_value << "\n";
      }
    }
    os << "\n";
  }

  os << ".text\n";
  for (const auto& function : module.GetFunctions()) {
    os << ".global " << function->GetName() << "\n";
    os << ".type " << function->GetName() << ", %function\n";
    os << function->GetName() << ":\n";

    int pseudo_label_id = 0;
    for (const auto& block : function->GetBlocks()) {
      os << ".L" << function->GetName() << "_" << block->GetName() << ":\n";
      
      for (const auto& inst : block->GetInstructions()) {
        const auto& ops = inst.GetOperands();
        switch (inst.GetOpcode()) {
          case Opcode::Prologue:
            os << "  stp x29, x30, [sp, #-16]!\n";
            os << "  mov x29, sp\n";
            if (function->GetFrameSize() > 0) {
              if (function->GetFrameSize() <= 4095) {
                os << "  sub sp, sp, #" << function->GetFrameSize() << "\n";
              } else {
                PrintMovImm(os, PhysReg::X11, function->GetFrameSize());
                os << "  sub sp, sp, x11\n";
              }
            }
            break;
          case Opcode::Epilogue:
            if (function->GetFrameSize() > 0) {
              if (function->GetFrameSize() <= 4095) {
                os << "  add sp, sp, #" << function->GetFrameSize() << "\n";
              } else {
                PrintMovImm(os, PhysReg::X11, function->GetFrameSize());
                os << "  add sp, sp, x11\n";
              }
            }
            os << "  ldp x29, x30, [sp], #16\n";
            break;
          case Opcode::MovImm:
            if (ops.at(1).GetKind() == Operand::Kind::Global) {
              os << "  adrp " << PhysRegName(ops.at(0).GetReg()) << ", " << ops.at(1).GetGlobal() << "\n";
              os << "  add " << PhysRegName(ops.at(0).GetReg()) << ", " << PhysRegName(ops.at(0).GetReg())
                 << ", :lo12:" << ops.at(1).GetGlobal() << "\n";
            } else {
              PrintMovImm(os, ops.at(0).GetReg(), ops.at(1).GetImm());
            }
            break;
          case Opcode::MovRR:
          case Opcode::PhiCopy: {
            const char* dst = PhysRegName(ops.at(0).GetReg());
            const char* src = PhysRegName(ops.at(1).GetReg());
            if (dst[0] == 's' && src[0] == 'w') {
              os << "  fmov " << dst << ", " << src << "\n";
            } else if (dst[0] == 'w' && src[0] == 's') {
              os << "  fmov " << dst << ", " << src << "\n";
            } else if (dst[0] == 's' && src[0] == 's') {
              os << "  fmov " << dst << ", " << src << "\n";
            } else {
              os << "  mov " << dst << ", " << src << "\n";
            }
            break;
          }
          case Opcode::LoadStack: {
            const auto& slot = GetFrameSlot(*function, ops.at(1));
            PrintStackAccess(os, *function, "ldur", ops.at(0).GetReg(), slot.offset);
            break;
          }
          case Opcode::StoreStack: {
            const auto& slot = GetFrameSlot(*function, ops.at(1));
            PrintStackAccess(os, *function, "stur", ops.at(0).GetReg(), slot.offset);
            break;
          }
          case Opcode::AddrStack: {
            const auto& slot = GetFrameSlot(*function, ops.at(1));
            const auto choice = ChooseFrameBase(*function, slot.offset);
            EmitAddrWithImm(os, ops.at(0).GetReg(), choice.base, choice.offset);
            break;
          }
          case Opcode::LoadGlobal:
            os << "  adrp x16, " << ops.at(1).GetGlobal() << "\n";
            os << "  add x16, x16, :lo12:" << ops.at(1).GetGlobal() << "\n";
            os << "  ldr " << PhysRegName(ops.at(0).GetReg()) << ", [x16]\n";
            break;
          case Opcode::StoreGlobal:
            os << "  adrp x16, " << ops.at(1).GetGlobal() << "\n";
            os << "  add x16, x16, :lo12:" << ops.at(1).GetGlobal() << "\n";
            os << "  str " << PhysRegName(ops.at(0).GetReg()) << ", [x16]\n";
            break;
          case Opcode::AddRR:
            os << "  add " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << "\n";
            break;
          case Opcode::AddRRI:
            os << "  add " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", #" << ops.at(2).GetImm() << "\n";
            break;
          case Opcode::AddRRR_LSL: {
            const char* reg2_name = PhysRegName(ops.at(2).GetReg());
            std::string reg2_str = reg2_name;
            std::string extension = "lsl";
            if (reg2_name[0] == 'w') {
              extension = "sxtw";
            }
            os << "  add " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", "
               << reg2_str << ", " << extension << " #" << ops.at(3).GetImm() << "\n";
            break;
          }
          case Opcode::SubRR:
            os << "  sub " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << "\n";
            break;
          case Opcode::MulRR:
            os << "  mul " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << "\n";
            break;
          case Opcode::MAddRRR:
            os << "  madd " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << ", "
               << PhysRegName(ops.at(3).GetReg()) << "\n";
            break;
          case Opcode::AsrRRI:
            os << "  asr " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", #"
               << ops.at(2).GetImm() << "\n";
            break;
          case Opcode::AndRRI:
            os << "  and " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", #"
               << ops.at(2).GetImm() << "\n";
            break;
          case Opcode::SDivRR:
            os << "  sdiv " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << "\n";
            break;
          case Opcode::MSubRRR:
            os << "  msub " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << ", "
               << PhysRegName(ops.at(3).GetReg()) << "\n";
            break;
          case Opcode::TstImm:
            os << "  tst " << PhysRegName(ops.at(0).GetReg()) << ", #"
               << ops.at(1).GetImm() << "\n";
            break;
          case Opcode::CmpImm:
            os << "  cmp " << PhysRegName(ops.at(0).GetReg()) << ", #"
               << ops.at(1).GetImm() << "\n";
            break;
          case Opcode::Sxtw:
            os << "  sxtw " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << "\n";
            break;
          case Opcode::NegR:
            os << "  neg " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << "\n";
            break;
          case Opcode::CmpRR:
            os << "  cmp " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << "\n";
            break;
          case Opcode::CSet:
            os << "  cset " << PhysRegName(ops.at(0).GetReg()) << ", "
               << CondCodeName(ops.at(1).GetCond()) << "\n";
            break;
          case Opcode::FAdd:
            os << "  fadd " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << "\n";
            break;
          case Opcode::FSub:
            os << "  fsub " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << "\n";
            break;
          case Opcode::FMUL:
            os << "  fmul " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << "\n";
            break;
          case Opcode::FDiv:
            os << "  fdiv " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << "\n";
            break;
          case Opcode::FNeg:
            os << "  fneg " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << "\n";
            break;
          case Opcode::FCmp:
            os << "  fcmp " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << "\n";
            break;
          case Opcode::FCvtSI2FP:
            os << "  scvtf " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << "\n";
            break;
          case Opcode::FCvtFP2SI:
            os << "  fcvtzs " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << "\n";
            break;
          case Opcode::LoadR:
            os << "  ldr " << PhysRegName(ops.at(0).GetReg()) << ", ["
               << PhysRegName(ops.at(1).GetReg()) << "]\n";
            break;
          case Opcode::StoreR:
            os << "  str " << PhysRegName(ops.at(0).GetReg()) << ", ["
               << PhysRegName(ops.at(1).GetReg()) << "]\n";
            break;
          case Opcode::VecZero4S:
            os << "  movi v1.4s, #0\n";
            os << "  movi v2.4s, #0\n";
            os << "  movi v3.4s, #0\n";
            os << "  movi v4.4s, #0\n";
            break;
          case Opcode::VecSquareAcc128:
            for (int offset = 0; offset < 512; offset += 16) {
              const int acc = 1 + ((offset / 16) & 3);
              os << "  ldr q0, [" << PhysRegName(ops.at(0).GetReg());
              if (offset != 0) {
                os << ", #" << offset;
              }
              os << "]\n";
              os << "  mul v0.4s, v0.4s, v0.4s\n";
              os << "  add v" << acc << ".4s, v" << acc
                 << ".4s, v0.4s\n";
            }
            break;
          case Opcode::VecReduce4S:
            os << "  add v1.4s, v1.4s, v2.4s\n";
            os << "  add v3.4s, v3.4s, v4.4s\n";
            os << "  add v1.4s, v1.4s, v3.4s\n";
            os << "  addv s0, v1.4s\n";
            os << "  fmov " << PhysRegName(ops.at(0).GetReg()) << ", s0\n";
            break;
          case Opcode::VecDotAcc128:
            os << "  add x16, " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << ", sxtw #2\n";
            os << "  add x17, " << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << ", sxtw #2\n";
            for (int offset = 0; offset < 512; offset += 16) {
              const int acc = 1 + ((offset / 16) & 3);
              os << "  ldr q0, [x16";
              if (offset != 0) {
                os << ", #" << offset;
              }
              os << "]\n";
              os << "  ldr q5, [x17";
              if (offset != 0) {
                os << ", #" << offset;
              }
              os << "]\n";
              os << "  fmla v" << acc << ".4s, v0.4s, v5.4s\n";
            }
            break;
          case Opcode::VecReduceF32:
            os << "  fadd v1.4s, v1.4s, v2.4s\n";
            os << "  fadd v3.4s, v3.4s, v4.4s\n";
            os << "  fadd v1.4s, v1.4s, v3.4s\n";
            os << "  faddp v1.4s, v1.4s, v1.4s\n";
            os << "  faddp v1.4s, v1.4s, v1.4s\n";
            os << "  fmov " << PhysRegName(ops.at(0).GetReg()) << ", s1\n";
            break;
          case Opcode::VecFillF32Range: {
            const std::string prefix =
                ".L" + function->GetName() + "_vecfill_" +
                std::to_string(pseudo_label_id++);
            os << "  cmp " << PhysRegName(ops.at(1).GetReg()) << ", "
               << PhysRegName(ops.at(2).GetReg()) << "\n";
            os << "  b.ge " << prefix << "_end\n";
            os << "  add x16, " << PhysRegName(ops.at(0).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << ", sxtw #2\n";
            os << "  sub w17, " << PhysRegName(ops.at(2).GetReg()) << ", "
               << PhysRegName(ops.at(1).GetReg()) << "\n";
            os << "  dup v0.4s, " << VecLaneName(ops.at(3).GetReg()) << "\n";
            os << "  cmp w17, #64\n";
            os << "  b.lt " << prefix << "_vec16\n";
            os << prefix << "_vec64:\n";
            os << "  stp q0, q0, [x16], #32\n";
            os << "  stp q0, q0, [x16], #32\n";
            os << "  stp q0, q0, [x16], #32\n";
            os << "  stp q0, q0, [x16], #32\n";
            os << "  stp q0, q0, [x16], #32\n";
            os << "  stp q0, q0, [x16], #32\n";
            os << "  stp q0, q0, [x16], #32\n";
            os << "  stp q0, q0, [x16], #32\n";
            os << "  sub w17, w17, #64\n";
            os << "  cmp w17, #64\n";
            os << "  b.ge " << prefix << "_vec64\n";
            os << prefix << "_vec16:\n";
            os << "  cmp w17, #16\n";
            os << "  b.lt " << prefix << "_vec8\n";
            os << "  stp q0, q0, [x16], #32\n";
            os << "  stp q0, q0, [x16], #32\n";
            os << "  sub w17, w17, #16\n";
            os << "  cmp w17, #16\n";
            os << "  b.ge " << prefix << "_vec16\n";
            os << prefix << "_vec8:\n";
            os << "  cmp w17, #8\n";
            os << "  b.lt " << prefix << "_vec4\n";
            os << "  stp q0, q0, [x16], #32\n";
            os << "  sub w17, w17, #8\n";
            os << prefix << "_vec4:\n";
            os << "  cmp w17, #4\n";
            os << "  b.lt " << prefix << "_scalar\n";
            os << "  str q0, [x16], #16\n";
            os << "  sub w17, w17, #4\n";
            os << prefix << "_scalar:\n";
            os << "  cmp w17, #0\n";
            os << "  b.le " << prefix << "_end\n";
            os << "  str " << PhysRegName(ops.at(3).GetReg())
               << ", [x16], #4\n";
            os << "  sub w17, w17, #1\n";
            os << "  b " << prefix << "_scalar\n";
            os << prefix << "_end:\n";
            break;
          }
          case Opcode::VecLifeStep4: {
            const std::string prefix =
                ".L" + function->GetName() + "_veclife_" +
                std::to_string(pseudo_label_id++);
            const std::string header_label =
                ".L" + function->GetName() + "_" + block->GetName();
            PrintStackAccess(os, *function, "ldur", PhysReg::X10,
                             GetFrameSlot(*function, ops.at(0)).offset);
            PrintStackAccess(os, *function, "ldur", PhysReg::X11,
                             GetFrameSlot(*function, ops.at(1)).offset);
            PrintStackAccess(os, *function, "ldur", PhysReg::X15,
                             GetFrameSlot(*function, ops.at(2)).offset);
            PrintStackAccess(os, *function, "ldur", PhysReg::X17,
                             GetFrameSlot(*function, ops.at(3)).offset);
            auto emit_pointer_setup = [&]() {
              os << "  add x10, x10, " << PhysRegName(ops.at(4).GetReg())
                 << ", sxtw #2\n";
              os << "  sub x10, x10, #4\n";
              os << "  add x11, x11, " << PhysRegName(ops.at(4).GetReg())
                 << ", sxtw #2\n";
              os << "  sub x11, x11, #4\n";
              os << "  add x15, x15, " << PhysRegName(ops.at(4).GetReg())
                 << ", sxtw #2\n";
              os << "  sub x15, x15, #4\n";
              os << "  add x17, x17, " << PhysRegName(ops.at(4).GetReg())
                 << ", sxtw #2\n";
            };
            auto emit_life_constants = [&]() {
              os << "  movi v31.4s, #1\n";
              os << "  movi v30.4s, #2\n";
              os << "  movi v29.4s, #3\n";
            };

            os << "  sub w13, " << PhysRegName(ops.at(5).GetReg())
               << ", #10\n";
            os << "  cmp " << PhysRegName(ops.at(4).GetReg())
               << ", w13\n";
            os << "  b.gt " << prefix << "_vec4_entry\n";
            emit_pointer_setup();
            emit_life_constants();
            os << prefix << "_loop8:\n";
            os << "  ldr q4, [x10], #16\n";
            os << "  ldr q5, [x10], #16\n";
            os << "  ldr q6, [x10]\n";
            os << "  ext v7.16b, v4.16b, v5.16b, #4\n";
            os << "  ext v16.16b, v4.16b, v5.16b, #8\n";
            os << "  add v0.4s, v4.4s, v7.4s\n";
            os << "  add v0.4s, v0.4s, v16.4s\n";
            os << "  ext v7.16b, v5.16b, v6.16b, #4\n";
            os << "  ext v16.16b, v5.16b, v6.16b, #8\n";
            os << "  add v8.4s, v5.4s, v7.4s\n";
            os << "  add v8.4s, v8.4s, v16.4s\n";
            os << "  ldr q4, [x11], #16\n";
            os << "  ldr q5, [x11], #16\n";
            os << "  ldr q6, [x11]\n";
            os << "  ext v2.16b, v4.16b, v5.16b, #4\n";
            os << "  ext v16.16b, v4.16b, v5.16b, #8\n";
            os << "  add v0.4s, v0.4s, v4.4s\n";
            os << "  add v0.4s, v0.4s, v16.4s\n";
            os << "  ext v9.16b, v5.16b, v6.16b, #4\n";
            os << "  ext v16.16b, v5.16b, v6.16b, #8\n";
            os << "  add v8.4s, v8.4s, v5.4s\n";
            os << "  add v8.4s, v8.4s, v16.4s\n";
            os << "  ldr q4, [x15], #16\n";
            os << "  ldr q5, [x15], #16\n";
            os << "  ldr q6, [x15]\n";
            os << "  ext v7.16b, v4.16b, v5.16b, #4\n";
            os << "  ext v16.16b, v4.16b, v5.16b, #8\n";
            os << "  add v0.4s, v0.4s, v4.4s\n";
            os << "  add v0.4s, v0.4s, v7.4s\n";
            os << "  add v0.4s, v0.4s, v16.4s\n";
            os << "  ext v7.16b, v5.16b, v6.16b, #4\n";
            os << "  ext v16.16b, v5.16b, v6.16b, #8\n";
            os << "  add v8.4s, v8.4s, v5.4s\n";
            os << "  add v8.4s, v8.4s, v7.4s\n";
            os << "  add v8.4s, v8.4s, v16.4s\n";
            os << "  cmeq v1.4s, v0.4s, v29.4s\n";
            os << "  cmeq v3.4s, v0.4s, v30.4s\n";
            os << "  and v3.16b, v3.16b, v2.16b\n";
            os << "  orr v1.16b, v1.16b, v3.16b\n";
            os << "  and v1.16b, v1.16b, v31.16b\n";
            os << "  cmeq v10.4s, v8.4s, v29.4s\n";
            os << "  cmeq v11.4s, v8.4s, v30.4s\n";
            os << "  and v11.16b, v11.16b, v9.16b\n";
            os << "  orr v10.16b, v10.16b, v11.16b\n";
            os << "  and v10.16b, v10.16b, v31.16b\n";
            os << "  stp q1, q10, [x17], #32\n";
            os << "  add " << PhysRegName(ops.at(4).GetReg()) << ", "
               << PhysRegName(ops.at(4).GetReg()) << ", #8\n";
            os << "  cmp " << PhysRegName(ops.at(4).GetReg())
               << ", w13\n";
            os << "  b.le " << prefix << "_loop8\n";
            os << "  b " << prefix << "_vec4_after_vector\n";
            os << prefix << "_vec4_entry:\n";
            os << "  sub w13, " << PhysRegName(ops.at(5).GetReg())
               << ", #6\n";
            os << "  cmp " << PhysRegName(ops.at(4).GetReg())
               << ", w13\n";
            os << "  b.gt " << prefix << "_end\n";
            emit_pointer_setup();
            emit_life_constants();
            os << prefix << "_vec4_after_vector:\n";
            os << "  sub w13, " << PhysRegName(ops.at(5).GetReg())
               << ", #6\n";
            os << "  cmp " << PhysRegName(ops.at(4).GetReg())
               << ", w13\n";
            os << "  b.gt " << prefix << "_done\n";
            os << prefix << "_loop4:\n";
            os << "  ldr q4, [x10], #16\n";
            os << "  ldr q5, [x10]\n";
            os << "  ext v6.16b, v4.16b, v5.16b, #4\n";
            os << "  ext v7.16b, v4.16b, v5.16b, #8\n";
            os << "  add v0.4s, v4.4s, v6.4s\n";
            os << "  add v0.4s, v0.4s, v7.4s\n";
            os << "  ldr q4, [x11], #16\n";
            os << "  ldr q5, [x11]\n";
            os << "  ext v2.16b, v4.16b, v5.16b, #4\n";
            os << "  ext v7.16b, v4.16b, v5.16b, #8\n";
            os << "  add v0.4s, v0.4s, v4.4s\n";
            os << "  add v0.4s, v0.4s, v7.4s\n";
            os << "  ldr q4, [x15], #16\n";
            os << "  ldr q5, [x15]\n";
            os << "  ext v6.16b, v4.16b, v5.16b, #4\n";
            os << "  ext v7.16b, v4.16b, v5.16b, #8\n";
            os << "  add v0.4s, v0.4s, v4.4s\n";
            os << "  add v0.4s, v0.4s, v6.4s\n";
            os << "  add v0.4s, v0.4s, v7.4s\n";
            os << "  cmeq v1.4s, v0.4s, v29.4s\n";
            os << "  cmeq v3.4s, v0.4s, v30.4s\n";
            os << "  and v3.16b, v3.16b, v2.16b\n";
            os << "  orr v1.16b, v1.16b, v3.16b\n";
            os << "  and v1.16b, v1.16b, v31.16b\n";
            os << "  str q1, [x17], #16\n";
            os << "  add " << PhysRegName(ops.at(4).GetReg()) << ", "
               << PhysRegName(ops.at(4).GetReg()) << ", #4\n";
            os << "  cmp " << PhysRegName(ops.at(4).GetReg())
               << ", w13\n";
            os << "  b.le " << prefix << "_loop4\n";
            os << prefix << "_done:\n";
            PrintStackAccess(os, *function, "stur", ops.at(4).GetReg(),
                             GetFrameSlot(*function, ops.at(6)).offset);
            os << "  b " << header_label << "\n";
            os << prefix << "_end:\n";
            break;
          }
          case Opcode::Call:
            os << "  bl " << ops.at(0).GetLabel() << "\n";
            break;
          case Opcode::B:
            os << "  b .L" << function->GetName() << "_" << ops.at(0).GetLabel() << "\n";
            break;
          case Opcode::BCond:
            os << "  cmp " << PhysRegName(ops.at(1).GetReg()) << ", #0\n";
            os << "  b." << CondCodeName(ops.at(0).GetCond()) << " .L" << function->GetName() << "_" << ops.at(2).GetLabel() << "\n";
            break;
          case Opcode::BCondFlag:
            os << "  b." << CondCodeName(ops.at(0).GetCond()) << " .L" << function->GetName() << "_" << ops.at(1).GetLabel() << "\n";
            break;
          case Opcode::Ret:
            os << "  ret\n";
            break;
        }
      }
    }
    os << ".size " << function->GetName() << ", .-" << function->GetName() << "\n\n";
  }
}

}  // namespace mir
