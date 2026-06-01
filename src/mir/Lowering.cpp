#include "mir/MIR.h"

#include <cstring>
#include <stdexcept>
#include <unordered_map>

#include "ir/IR.h"
#include "utils/Log.h"

namespace mir {
namespace {

struct ValueLoc {
  enum class Kind { FrameSlot, VReg };

  Kind kind = Kind::FrameSlot;
  int value = -1;

  static ValueLoc FrameSlot(int index) { return ValueLoc{Kind::FrameSlot, index}; }
  static ValueLoc VReg(int id) { return ValueLoc{Kind::VReg, id}; }
};

using ValueLocMap = std::unordered_map<const ir::Value*, ValueLoc>;
using PhiMap =
    std::unordered_map<const ir::BasicBlock*, std::vector<const ir::PhiInst*>>;
using EdgeBlockMap =
    std::unordered_map<const ir::BasicBlock*, std::vector<MachineBasicBlock*>>;

int AlignTo(int value, int align) {
  return ((value + align - 1) / align) * align;
}

bool IsPointerLike(const ir::Type& ty) {
  return ty.IsPointer() || ty.IsPtrInt32() || ty.IsPtrFloat();
}

bool IsFloatLike(const ir::Type& ty) { return ty.IsFloat(); }

RegClass GetRegClass(const ir::Type& ty) {
  if (IsFloatLike(ty)) return RegClass::FPR32;
  if (IsPointerLike(ty)) return RegClass::GPR64;
  return RegClass::GPR32;
}

size_t GetTypeSize(const ir::Type& ty) {
  if (ty.IsInt32() || ty.IsFloat()) return 4;
  if (ty.IsPointer() || ty.IsPtrInt32() || ty.IsPtrFloat()) return 8;
  if (ty.IsArray()) {
    return ty.GetNumElements() * GetTypeSize(*ty.GetElementType());
  }
  return 0;
}

struct ArgLoc {
  bool in_reg = false;
  PhysReg reg = PhysReg::W0;
  int stack_offset = 0;
};

ArgLoc GetFunctionArgLoc(const ir::Function& func, size_t arg_no) {
  int gpr_idx = 0;
  int fpr_idx = 0;
  int stack_slots = 0;

  const auto& args = func.GetArgs();
  for (size_t i = 0; i < args.size(); ++i) {
    const auto& ty = *args[i]->GetType();
    const bool is_float = IsFloatLike(ty);
    const bool is_ptr = IsPointerLike(ty);

    ArgLoc loc;
    if (is_float && fpr_idx < 8) {
      loc.in_reg = true;
      loc.reg = static_cast<PhysReg>((int)PhysReg::S0 + fpr_idx);
      ++fpr_idx;
    } else if (!is_float && gpr_idx < 8) {
      loc.in_reg = true;
      loc.reg = is_ptr ? static_cast<PhysReg>((int)PhysReg::X0 + gpr_idx)
                       : static_cast<PhysReg>((int)PhysReg::W0 + gpr_idx);
      ++gpr_idx;
    } else {
      loc.in_reg = false;
      loc.stack_offset = stack_slots * 8;
      ++stack_slots;
    }

    if (i == arg_no) return loc;
  }

  throw std::runtime_error(
      FormatError("mir", "函数参数索引越界: " + std::to_string(arg_no)));
}

Operand CreateVReg(MachineFunction& function, RegClass reg_class) {
  return Operand::VReg(function.CreateVReg(reg_class));
}

void RememberVReg(ValueLocMap& locs, const ir::Value* value, const Operand& operand) {
  if (!value || operand.GetKind() != Operand::Kind::VReg) return;
  locs[value] = ValueLoc::VReg(operand.GetVReg());
}

std::vector<const ir::PhiInst*> CollectPhis(const ir::BasicBlock& block) {
  std::vector<const ir::PhiInst*> phis;
  for (const auto& inst : block.GetInstructions()) {
    auto* phi = dynamic_cast<const ir::PhiInst*>(inst.get());
    if (!phi) break;
    phis.push_back(phi);
  }
  return phis;
}

void BindValueLocation(const ir::Value& value, const Operand& result,
                       MachineFunction& function, MachineBasicBlock& block,
                       ValueLocMap& locs) {
  if (result.GetKind() != Operand::Kind::VReg) return;
  auto* def_inst = dynamic_cast<const ir::Instruction*>(&value);
  bool is_block_local = false;
  if (def_inst && def_inst->GetParent()) {
    is_block_local = true;
    auto* def_block = def_inst->GetParent();
    for (const auto& use : value.GetUses()) {
      auto* user_inst = dynamic_cast<ir::Instruction*>(use.GetUser());
      if (!user_inst || user_inst->GetParent() != def_block) {
        is_block_local = false;
        break;
      }
    }
  }

  if (is_block_local) {
    RememberVReg(locs, &value, result);
    return;
  }

  int slot = function.CreateFrameIndex(static_cast<int>(GetTypeSize(*value.GetType())));
  block.Append(Opcode::StoreStack, {result, Operand::FrameIndex(slot)});
  locs[&value] = ValueLoc::FrameSlot(slot);
}

Operand MaterializeValue(const ir::Value* value, MachineFunction& function,
                         const ValueLocMap& locs, MachineBasicBlock& block) {
  if (!value || !value->GetType()) {
    throw std::runtime_error(FormatError("mir", "无法物化空值或缺失类型的值"));
  }

  if (auto* constant = dynamic_cast<const ir::ConstantInt*>(value)) {
    Operand dst = CreateVReg(function, RegClass::GPR32);
    block.Append(Opcode::MovImm, {dst, Operand::Imm(constant->GetValue())});
    return dst;
  }

  if (auto* cf = dynamic_cast<const ir::ConstantFloat*>(value)) {
    float f = cf->GetValue();
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    Operand bits_reg = CreateVReg(function, RegClass::GPR32);
    Operand dst = CreateVReg(function, RegClass::FPR32);
    block.Append(Opcode::MovImm, {bits_reg, Operand::Imm(static_cast<int>(bits))});
    block.Append(Opcode::MovRR, {dst, bits_reg});
    return dst;
  }

  if (auto* gv = dynamic_cast<const ir::GlobalVariable*>(value)) {
    Operand dst = CreateVReg(function, GetRegClass(*gv->GetType()));
    block.Append(Opcode::LoadGlobal, {dst, Operand::Global(gv->GetName())});
    return dst;
  }

  auto it = locs.find(value);
  if (it == locs.end()) {
    throw std::runtime_error(
        FormatError("mir", "找不到值对应的位置: " + value->GetName()));
  }

  if (it->second.kind == ValueLoc::Kind::VReg) {
    return Operand::VReg(it->second.value);
  }

  Operand dst = CreateVReg(function, GetRegClass(*value->GetType()));
  block.Append(Opcode::LoadStack, {dst, Operand::FrameIndex(it->second.value)});
  return dst;
}

Operand MaterializeAddress(const ir::Value* value, MachineFunction& function,
                           const ValueLocMap& locs, MachineBasicBlock& block) {
  if (auto* gv = dynamic_cast<const ir::GlobalVariable*>(value)) {
    Operand dst = CreateVReg(function, RegClass::GPR64);
    block.Append(Opcode::MovImm, {dst, Operand::Global(gv->GetName())});
    return dst;
  }

  auto it = locs.find(value);
  if (it == locs.end()) {
    throw std::runtime_error(FormatError("mir", "无法获取地址: " + value->GetName()));
  }

  if (it->second.kind == ValueLoc::Kind::VReg) {
    return Operand::VReg(it->second.value);
  }

  Operand dst = CreateVReg(function, RegClass::GPR64);
  if (dynamic_cast<const ir::AllocaInst*>(value)) {
    block.Append(Opcode::AddrStack, {dst, Operand::FrameIndex(it->second.value)});
  } else {
    block.Append(Opcode::LoadStack, {dst, Operand::FrameIndex(it->second.value)});
  }
  return dst;
}

bool IsPowerOfTwo(size_t value) {
  return value != 0 && (value & (value - 1)) == 0;
}

bool IsPositivePowerOfTwo(int value) {
  return value > 0 && (value & (value - 1)) == 0;
}

int Log2Size(size_t value) {
  int shift = 0;
  while (value > 1) {
    value >>= 1;
    ++shift;
  }
  return shift;
}

int Log2Int(int value) {
  int shift = 0;
  while (value > 1) {
    value >>= 1;
    ++shift;
  }
  return shift;
}

CondCode CondCodeForCmp(ir::CmpOp ir_cc, bool is_float_cmp) {
  switch (ir_cc) {
    case ir::CmpOp::Eq:
      return CondCode::EQ;
    case ir::CmpOp::Ne:
      return CondCode::NE;
    case ir::CmpOp::Lt:
      return is_float_cmp ? CondCode::MI : CondCode::LT;
    case ir::CmpOp::Le:
      return is_float_cmp ? CondCode::LS : CondCode::LE;
    case ir::CmpOp::Gt:
      return CondCode::GT;
    case ir::CmpOp::Ge:
      return CondCode::GE;
  }
  return CondCode::EQ;
}

bool IsOnlyUsedByLocalCondBranch(const ir::Instruction& inst) {
  if (inst.GetUses().empty()) return false;
  for (const auto& use : inst.GetUses()) {
    auto* user_inst = dynamic_cast<ir::Instruction*>(use.GetUser());
    if (!user_inst || user_inst->GetOpcode() != ir::Opcode::CondBr ||
        user_inst->GetParent() != inst.GetParent()) {
      return false;
    }
  }
  return true;
}

void LowerSignedDivPow2(MachineFunction& function, MachineBasicBlock& block,
                        const Operand& dst, const Operand& lhs, int divisor) {
  const int shift = Log2Int(divisor);
  if (shift == 0) {
    block.Append(Opcode::MovRR, {dst, lhs});
    return;
  }

  Operand sign = CreateVReg(function, RegClass::GPR32);
  Operand bias = CreateVReg(function, RegClass::GPR32);
  Operand adjusted = CreateVReg(function, RegClass::GPR32);
  block.Append(Opcode::AsrRRI, {sign, lhs, Operand::Imm(31)});
  block.Append(Opcode::AndRRI, {bias, sign, Operand::Imm(divisor - 1)});
  block.Append(Opcode::AddRR, {adjusted, lhs, bias});
  block.Append(Opcode::AsrRRI, {dst, adjusted, Operand::Imm(shift)});
}

void AddConstantOffset(MachineFunction& function, MachineBasicBlock& block,
                       Operand& acc, long long offset) {
  if (offset == 0) return;
  if (offset > 0 && offset <= 4095) {
    block.Append(Opcode::AddRRI, {acc, acc, Operand::Imm(static_cast<int>(offset))});
    return;
  }

  Operand offset_reg = CreateVReg(function, RegClass::GPR64);
  block.Append(Opcode::MovImm, {offset_reg, Operand::Imm(static_cast<int>(offset))});
  block.Append(Opcode::AddRR, {acc, acc, offset_reg});
}

void AddScaledIndex(MachineFunction& function, MachineBasicBlock& block,
                    Operand& acc, ir::Value* index_val, size_t element_size,
                    const ValueLocMap& locs) {
  if (auto* ci = dynamic_cast<ir::ConstantInt*>(index_val)) {
    AddConstantOffset(function, block, acc,
                      static_cast<long long>(ci->GetValue()) *
                          static_cast<long long>(element_size));
    return;
  }

  Operand index = MaterializeValue(index_val, function, locs, block);
  if (IsPowerOfTwo(element_size)) {
    const int shift = Log2Size(element_size);
    if (shift <= 4) {
      block.Append(Opcode::AddRRR_LSL, {acc, acc, index, Operand::Imm(shift)});
      return;
    }
    Operand xindex = CreateVReg(function, RegClass::GPR64);
    block.Append(Opcode::Sxtw, {xindex, index});
    block.Append(Opcode::AddRRR_LSL, {acc, acc, xindex, Operand::Imm(shift)});
    return;
  }

  Operand xindex = CreateVReg(function, RegClass::GPR64);
  Operand scale = CreateVReg(function, RegClass::GPR64);
  block.Append(Opcode::Sxtw, {xindex, index});
  block.Append(Opcode::MovImm, {scale, Operand::Imm(static_cast<int>(element_size))});
  block.Append(Opcode::MulRR, {xindex, xindex, scale});
  block.Append(Opcode::AddRR, {acc, acc, xindex});
}

void LowerInstruction(const ir::Instruction& inst, MachineFunction& function,
                      MachineBasicBlock& block, ValueLocMap& locs) {
  switch (inst.GetOpcode()) {
    case ir::Opcode::Alloca: {
      auto& alloca = static_cast<const ir::AllocaInst&>(inst);
      size_t size = GetTypeSize(*alloca.GetType()->GetPointedType());
      locs.emplace(&inst,
                   ValueLoc::FrameSlot(function.CreateFrameIndex(static_cast<int>(size))));
      return;
    }
    case ir::Opcode::Store: {
      auto& store = static_cast<const ir::StoreInst&>(inst);
      Operand value_op = MaterializeValue(store.GetValue(), function, locs, block);
      if (auto* gv = dynamic_cast<const ir::GlobalVariable*>(store.GetPtr())) {
        block.Append(Opcode::StoreGlobal, {value_op, Operand::Global(gv->GetName())});
      } else if (auto* alloca = dynamic_cast<const ir::AllocaInst*>(store.GetPtr())) {
        auto it = locs.find(alloca);
        if (it == locs.end() || it->second.kind != ValueLoc::Kind::FrameSlot) {
          throw std::runtime_error("Alloca not found");
        }
        block.Append(Opcode::StoreStack, {value_op, Operand::FrameIndex(it->second.value)});
      } else {
        Operand addr = MaterializeAddress(store.GetPtr(), function, locs, block);
        block.Append(Opcode::StoreR, {value_op, addr});
      }
      return;
    }
    case ir::Opcode::Load: {
      auto& load = static_cast<const ir::LoadInst&>(inst);
      Operand dst = CreateVReg(function, GetRegClass(*load.GetType()));

      if (auto* gv = dynamic_cast<const ir::GlobalVariable*>(load.GetPtr())) {
        block.Append(Opcode::LoadGlobal, {dst, Operand::Global(gv->GetName())});
      } else if (auto* alloca = dynamic_cast<const ir::AllocaInst*>(load.GetPtr())) {
        auto it = locs.find(alloca);
        if (it == locs.end() || it->second.kind != ValueLoc::Kind::FrameSlot) {
          throw std::runtime_error("Alloca not found");
        }
        block.Append(Opcode::LoadStack, {dst, Operand::FrameIndex(it->second.value)});
      } else {
        Operand addr = MaterializeAddress(load.GetPtr(), function, locs, block);
        block.Append(Opcode::LoadR, {dst, addr});
      }

      BindValueLocation(inst, dst, function, block, locs);
      return;
    }
    case ir::Opcode::GEP: {
      auto& gep = static_cast<const ir::GEPInst&>(inst);
      Operand base = MaterializeAddress(gep.GetPtr(), function, locs, block);
      Operand acc = CreateVReg(function, RegClass::GPR64);
      block.Append(Opcode::MovRR, {acc, base});

      std::shared_ptr<ir::Type> cur_ty = gep.GetPtr()->GetType()->GetPointedType();
      for (size_t i = 0; i < gep.GetIndices().size(); ++i) {
        ir::Value* index_val = gep.GetIndices()[i];

        if (i == 0) {
          size_t element_size = GetTypeSize(*cur_ty);
          AddScaledIndex(function, block, acc, index_val, element_size, locs);
          continue;
        }

        if (!cur_ty->IsArray()) {
          throw std::runtime_error(FormatError("mir", "GEP 索引超出范围或类型不是数组"));
        }
        size_t element_size = GetTypeSize(*cur_ty->GetElementType());
        AddScaledIndex(function, block, acc, index_val, element_size, locs);
        cur_ty = cur_ty->GetElementType();
      }

      BindValueLocation(inst, acc, function, block, locs);
      return;
    }
    case ir::Opcode::Call: {
      auto& call = static_cast<const ir::CallInst&>(inst);
      const auto& args = call.GetArgs();

      std::vector<ArgLoc> arg_locs(args.size());
      int gpr_idx = 0;
      int fpr_idx = 0;
      int stack_slots = 0;
      for (size_t i = 0; i < args.size(); ++i) {
        const auto& ty = *args[i]->GetType();
        const bool is_float = IsFloatLike(ty);
        const bool is_ptr = IsPointerLike(ty);
        if (is_float && fpr_idx < 8) {
          arg_locs[i] = ArgLoc{true, static_cast<PhysReg>((int)PhysReg::S0 + fpr_idx), 0};
          ++fpr_idx;
        } else if (!is_float && gpr_idx < 8) {
          arg_locs[i] = ArgLoc{
              true,
              is_ptr ? static_cast<PhysReg>((int)PhysReg::X0 + gpr_idx)
                     : static_cast<PhysReg>((int)PhysReg::W0 + gpr_idx),
              0};
          ++gpr_idx;
        } else {
          arg_locs[i] = ArgLoc{false, PhysReg::W0, stack_slots * 8};
          ++stack_slots;
        }
      }

      int stack_arg_size = 0;
      if (stack_slots > 0) {
        stack_arg_size = AlignTo(stack_slots * 8, 16);
        block.Append(Opcode::MovImm,
                     {Operand::Reg(PhysReg::X11), Operand::Imm(stack_arg_size)});
        block.Append(Opcode::SubRR, {Operand::Reg(PhysReg::SP),
                                     Operand::Reg(PhysReg::SP),
                                     Operand::Reg(PhysReg::X11)});
      }

      for (size_t i = 0; i < args.size(); ++i) {
        const ArgLoc& loc = arg_locs[i];
        Operand src = MaterializeValue(args[i], function, locs, block);
        if (loc.in_reg) {
          block.Append(Opcode::MovRR, {Operand::Reg(loc.reg), src});
          continue;
        }

        if (loc.stack_offset == 0) {
          block.Append(Opcode::MovRR,
                       {Operand::Reg(PhysReg::X10), Operand::Reg(PhysReg::SP)});
        } else if (loc.stack_offset <= 4095) {
          block.Append(Opcode::AddRRI, {Operand::Reg(PhysReg::X10),
                                        Operand::Reg(PhysReg::SP),
                                        Operand::Imm(loc.stack_offset)});
        } else {
          block.Append(Opcode::MovImm,
                       {Operand::Reg(PhysReg::X11), Operand::Imm(loc.stack_offset)});
          block.Append(Opcode::AddRR, {Operand::Reg(PhysReg::X10),
                                       Operand::Reg(PhysReg::SP),
                                       Operand::Reg(PhysReg::X11)});
        }
        block.Append(Opcode::StoreR, {src, Operand::Reg(PhysReg::X10)});
      }

      block.Append(Opcode::Call, {Operand::Label(call.GetFunc()->GetName())});

      if (stack_arg_size > 0) {
        block.Append(Opcode::MovImm,
                     {Operand::Reg(PhysReg::X11), Operand::Imm(stack_arg_size)});
        block.Append(Opcode::AddRR, {Operand::Reg(PhysReg::SP),
                                     Operand::Reg(PhysReg::SP),
                                     Operand::Reg(PhysReg::X11)});
      }

      if (!call.GetType()->IsVoid()) {
        Operand dst = CreateVReg(function, GetRegClass(*call.GetType()));
        PhysReg ret_reg = IsFloatLike(*call.GetType())
                              ? PhysReg::S0
                              : (IsPointerLike(*call.GetType()) ? PhysReg::X0
                                                                : PhysReg::W0);
        block.Append(Opcode::MovRR, {dst, Operand::Reg(ret_reg)});
        BindValueLocation(inst, dst, function, block, locs);
      }
      return;
    }
    case ir::Opcode::Add:
    case ir::Opcode::Sub:
    case ir::Opcode::Mul:
    case ir::Opcode::Div:
    case ir::Opcode::Mod: {
      auto& bin = static_cast<const ir::BinaryInst&>(inst);
      Operand lhs = MaterializeValue(bin.GetLhs(), function, locs, block);
      Operand dst = CreateVReg(function, GetRegClass(*bin.GetType()));

      if (bin.GetType()->IsFloat()) {
        Operand rhs = MaterializeValue(bin.GetRhs(), function, locs, block);
        Opcode op;
        if (inst.GetOpcode() == ir::Opcode::Add) op = Opcode::FAdd;
        else if (inst.GetOpcode() == ir::Opcode::Sub) op = Opcode::FSub;
        else if (inst.GetOpcode() == ir::Opcode::Mul) op = Opcode::FMUL;
        else if (inst.GetOpcode() == ir::Opcode::Div) op = Opcode::FDiv;
        else throw std::runtime_error("Float mod not supported");
        block.Append(op, {dst, lhs, rhs});
      } else if ((inst.GetOpcode() == ir::Opcode::Div ||
                  inst.GetOpcode() == ir::Opcode::Mod) &&
                 dynamic_cast<const ir::ConstantInt*>(bin.GetRhs()) &&
                 IsPositivePowerOfTwo(
                     static_cast<const ir::ConstantInt*>(bin.GetRhs())->GetValue())) {
        auto* divisor = static_cast<const ir::ConstantInt*>(bin.GetRhs());
        if (inst.GetOpcode() == ir::Opcode::Div) {
          LowerSignedDivPow2(function, block, dst, lhs, divisor->GetValue());
        } else {
          Operand q = CreateVReg(function, RegClass::GPR32);
          Operand rhs = CreateVReg(function, RegClass::GPR32);
          LowerSignedDivPow2(function, block, q, lhs, divisor->GetValue());
          block.Append(Opcode::MovImm, {rhs, Operand::Imm(divisor->GetValue())});
          block.Append(Opcode::MSubRRR, {dst, q, rhs, lhs});
        }
      } else if (inst.GetOpcode() == ir::Opcode::Add) {
        Operand rhs = MaterializeValue(bin.GetRhs(), function, locs, block);
        block.Append(Opcode::AddRR, {dst, lhs, rhs});
      } else if (inst.GetOpcode() == ir::Opcode::Sub) {
        Operand rhs = MaterializeValue(bin.GetRhs(), function, locs, block);
        block.Append(Opcode::SubRR, {dst, lhs, rhs});
      } else if (inst.GetOpcode() == ir::Opcode::Mul) {
        Operand rhs = MaterializeValue(bin.GetRhs(), function, locs, block);
        block.Append(Opcode::MulRR, {dst, lhs, rhs});
      } else if (inst.GetOpcode() == ir::Opcode::Div) {
        Operand rhs = MaterializeValue(bin.GetRhs(), function, locs, block);
        block.Append(Opcode::SDivRR, {dst, lhs, rhs});
      } else if (inst.GetOpcode() == ir::Opcode::Mod) {
        Operand rhs = MaterializeValue(bin.GetRhs(), function, locs, block);
        Operand q = CreateVReg(function, RegClass::GPR32);
        block.Append(Opcode::SDivRR, {q, lhs, rhs});
        block.Append(Opcode::MSubRRR, {dst, q, rhs, lhs});
      }

      BindValueLocation(inst, dst, function, block, locs);
      return;
    }
    case ir::Opcode::SIToFP: {
      auto& conv = static_cast<const ir::SIToFPInst&>(inst);
      Operand src = MaterializeValue(conv.GetOperand(0), function, locs, block);
      Operand dst = CreateVReg(function, RegClass::FPR32);
      block.Append(Opcode::FCvtSI2FP, {dst, src});
      BindValueLocation(inst, dst, function, block, locs);
      return;
    }
    case ir::Opcode::FPToSI: {
      auto& conv = static_cast<const ir::FPToSIInst&>(inst);
      Operand src = MaterializeValue(conv.GetOperand(0), function, locs, block);
      Operand dst = CreateVReg(function, RegClass::GPR32);
      block.Append(Opcode::FCvtFP2SI, {dst, src});
      BindValueLocation(inst, dst, function, block, locs);
      return;
    }
    case ir::Opcode::Cmp:
    case ir::Opcode::FCmp: {
      if (IsOnlyUsedByLocalCondBranch(inst)) {
        return;
      }

      ir::CmpOp ir_cc;
      Operand lhs = Operand::Reg(PhysReg::WZR);
      Operand rhs = Operand::Reg(PhysReg::WZR);
      const bool is_float_cmp = inst.GetOpcode() == ir::Opcode::FCmp;
      if (!is_float_cmp) {
        auto& cmp = static_cast<const ir::CmpInst&>(inst);
        lhs = MaterializeValue(cmp.GetLhs(), function, locs, block);
        rhs = MaterializeValue(cmp.GetRhs(), function, locs, block);
        block.Append(Opcode::CmpRR, {lhs, rhs});
        ir_cc = cmp.GetCmpOp();
      } else {
        auto& cmp = static_cast<const ir::FCmpInst&>(inst);
        lhs = MaterializeValue(cmp.GetLhs(), function, locs, block);
        rhs = MaterializeValue(cmp.GetRhs(), function, locs, block);
        block.Append(Opcode::FCmp, {lhs, rhs});
        ir_cc = cmp.GetCmpOp();
      }

      Operand dst = CreateVReg(function, RegClass::GPR32);
      block.Append(Opcode::CSet,
                   {dst, Operand::Cond(CondCodeForCmp(ir_cc, is_float_cmp))});
      BindValueLocation(inst, dst, function, block, locs);
      return;
    }
    case ir::Opcode::Zext: {
      auto& zext = static_cast<const ir::ZextInst&>(inst);
      Operand src = MaterializeValue(zext.GetValue(), function, locs, block);
      Operand dst = CreateVReg(function, RegClass::GPR32);
      block.Append(Opcode::MovRR, {dst, src});
      BindValueLocation(inst, dst, function, block, locs);
      return;
    }
    case ir::Opcode::Neg: {
      auto& unary = static_cast<const ir::UnaryInst&>(inst);
      Operand src = MaterializeValue(unary.GetUnaryOperand(), function, locs, block);
      Operand dst = CreateVReg(function, GetRegClass(*unary.GetType()));
      if (unary.GetType()->IsFloat()) {
        block.Append(Opcode::FNeg, {dst, src});
      } else {
        block.Append(Opcode::NegR, {dst, src});
      }
      RememberVReg(locs, &inst, dst);
      return;
    }
    case ir::Opcode::Br: {
      auto& br = static_cast<const ir::BranchInst&>(inst);
      block.Append(Opcode::B, {Operand::Label(br.GetDest()->GetName())});
      return;
    }
    case ir::Opcode::CondBr: {
      auto& cbr = static_cast<const ir::CondBranchInst&>(inst);
      if (auto* cmp = dynamic_cast<ir::CmpInst*>(cbr.GetCond())) {
        if (cmp->GetParent() == inst.GetParent() &&
            IsOnlyUsedByLocalCondBranch(*cmp)) {
          Operand lhs = MaterializeValue(cmp->GetLhs(), function, locs, block);
          Operand rhs = MaterializeValue(cmp->GetRhs(), function, locs, block);
          block.Append(Opcode::CmpRR, {lhs, rhs});
          block.Append(Opcode::BCondFlag,
                       {Operand::Cond(CondCodeForCmp(cmp->GetCmpOp(), false)),
                        Operand::Label(cbr.GetTrueBlock()->GetName())});
          block.Append(Opcode::B, {Operand::Label(cbr.GetFalseBlock()->GetName())});
          return;
        }
      }
      if (auto* cmp = dynamic_cast<ir::FCmpInst*>(cbr.GetCond())) {
        if (cmp->GetParent() == inst.GetParent() &&
            IsOnlyUsedByLocalCondBranch(*cmp)) {
          Operand lhs = MaterializeValue(cmp->GetLhs(), function, locs, block);
          Operand rhs = MaterializeValue(cmp->GetRhs(), function, locs, block);
          block.Append(Opcode::FCmp, {lhs, rhs});
          block.Append(Opcode::BCondFlag,
                       {Operand::Cond(CondCodeForCmp(cmp->GetCmpOp(), true)),
                        Operand::Label(cbr.GetTrueBlock()->GetName())});
          block.Append(Opcode::B, {Operand::Label(cbr.GetFalseBlock()->GetName())});
          return;
        }
      }

      Operand cond = MaterializeValue(cbr.GetCond(), function, locs, block);
      block.Append(Opcode::BCond,
                   {Operand::Cond(CondCode::NE), cond,
                    Operand::Label(cbr.GetTrueBlock()->GetName())});
      block.Append(Opcode::B, {Operand::Label(cbr.GetFalseBlock()->GetName())});
      return;
    }
    case ir::Opcode::Ret: {
      auto& ret = static_cast<const ir::ReturnInst&>(inst);
      if (auto* val = ret.GetValue()) {
        Operand src = MaterializeValue(val, function, locs, block);
        PhysReg ret_reg = IsFloatLike(*val->GetType())
                              ? PhysReg::S0
                              : (IsPointerLike(*val->GetType()) ? PhysReg::X0
                                                                : PhysReg::W0);
        block.Append(Opcode::MovRR, {Operand::Reg(ret_reg), src});
      }
      block.Append(Opcode::Ret);
      return;
    }
    default:
      throw std::runtime_error(
          FormatError("mir", "暂不支持该 IR 指令: " + std::to_string((int)inst.GetOpcode())));
  }
}

void MaterializeArguments(const ir::Function& ir_func, MachineFunction& machine_func,
                          MachineBasicBlock& entry_block, ValueLocMap& locs) {
  for (const auto& arg_ptr : ir_func.GetArgs()) {
    auto* arg = arg_ptr.get();
    if (!arg || !arg->GetType()) continue;

    int slot = machine_func.CreateFrameIndex(static_cast<int>(GetTypeSize(*arg->GetType())));
    locs[arg] = ValueLoc::FrameSlot(slot);
    ArgLoc loc = GetFunctionArgLoc(ir_func, arg->GetArgNo());

    if (loc.in_reg) {
      entry_block.Append(Opcode::StoreStack,
                         {Operand::Reg(loc.reg), Operand::FrameIndex(slot)});
      continue;
    }

    const int fp_offset = 16 + loc.stack_offset;
    if (fp_offset <= 4095) {
      entry_block.Append(Opcode::AddRRI,
                         {Operand::Reg(PhysReg::X10), Operand::Reg(PhysReg::X29),
                          Operand::Imm(fp_offset)});
    } else {
      entry_block.Append(Opcode::MovImm,
                         {Operand::Reg(PhysReg::X11), Operand::Imm(fp_offset)});
      entry_block.Append(Opcode::AddRR,
                         {Operand::Reg(PhysReg::X10), Operand::Reg(PhysReg::X29),
                          Operand::Reg(PhysReg::X11)});
    }

    PhysReg tmp = IsFloatLike(*arg->GetType())
                      ? PhysReg::S10
                      : (IsPointerLike(*arg->GetType()) ? PhysReg::X10 : PhysReg::W10);
    entry_block.Append(Opcode::LoadR, {Operand::Reg(tmp), Operand::Reg(PhysReg::X10)});
    entry_block.Append(Opcode::StoreStack, {Operand::Reg(tmp), Operand::FrameIndex(slot)});
  }
}

void RedirectMachineEdge(MachineBasicBlock& pred, const std::string& old_succ,
                         const std::string& new_succ) {
  for (auto& inst : pred.GetInstructions()) {
    auto& ops = inst.GetOperands();
    if (inst.GetOpcode() == Opcode::B && !ops.empty() &&
        ops[0].GetKind() == Operand::Kind::Label &&
        ops[0].GetLabel() == old_succ) {
      ops[0] = Operand::Label(new_succ);
      return;
    }
    if (inst.GetOpcode() == Opcode::BCond && ops.size() >= 3 &&
        ops[2].GetKind() == Operand::Kind::Label &&
        ops[2].GetLabel() == old_succ) {
      ops[2] = Operand::Label(new_succ);
      return;
    }
    if (inst.GetOpcode() == Opcode::BCondFlag && ops.size() >= 2 &&
        ops[1].GetKind() == Operand::Kind::Label &&
        ops[1].GetLabel() == old_succ) {
      ops[1] = Operand::Label(new_succ);
      return;
    }
  }
  throw std::runtime_error(FormatError("mir", "MIR 边重定向失败"));
}

void LowerPhiCopies(const ir::Function& ir_func, MachineFunction& machine_func,
                    std::unordered_map<const ir::BasicBlock*, MachineBasicBlock*>& block_map,
                    const PhiMap& block_phis, const ValueLocMap& locs,
                    EdgeBlockMap& edge_blocks_after_pred) {
  for (const auto& ir_bb : ir_func.GetBlocks()) {
    auto phi_it = block_phis.find(ir_bb.get());
    if (phi_it == block_phis.end() || phi_it->second.empty()) continue;

    for (auto* pred : ir_bb->GetPredecessors()) {
      if (!pred) continue;
      auto pred_it = block_map.find(pred);
      if (pred_it == block_map.end()) {
        throw std::runtime_error(FormatError("mir", "找不到 phi 前驱对应的 MIR 块"));
      }

      std::string edge_name = pred->GetName() + ".to." + ir_bb->GetName() + ".phi";
      auto& edge_block = machine_func.CreateBlock(edge_name);
      edge_blocks_after_pred[pred].push_back(&edge_block);
      RedirectMachineEdge(*pred_it->second, ir_bb->GetName(), edge_name);

      struct PendingPhiCopy {
        Operand dst;
        int scratch_slot = -1;
        int source_frame_slot = -1;
        RegClass reg_class = RegClass::GPR32;
      };
      std::vector<PendingPhiCopy> pending_copies;

      for (const auto* phi : phi_it->second) {
        Operand dst = MaterializeValue(phi, machine_func, locs, edge_block);
        bool matched = false;
        for (size_t i = 0; i < phi->GetNumIncoming(); ++i) {
          if (phi->GetIncomingBlock(i) != pred) continue;
          auto* incoming = phi->GetIncomingValue(i);
          RegClass reg_class = GetRegClass(*phi->GetType());
          auto loc_it = locs.find(incoming);
          if (loc_it != locs.end() &&
              loc_it->second.kind == ValueLoc::Kind::FrameSlot) {
            pending_copies.push_back({dst, -1, loc_it->second.value, reg_class});
            matched = true;
            break;
          }

          Operand src = MaterializeValue(incoming, machine_func, locs, edge_block);
          int scratch_slot =
              machine_func.CreateFrameIndex(static_cast<int>(GetTypeSize(*phi->GetType())));
          edge_block.Append(Opcode::StoreStack, {src, Operand::FrameIndex(scratch_slot)});
          pending_copies.push_back({dst, scratch_slot, -1, reg_class});
          matched = true;
          break;
        }
        if (!matched) {
          throw std::runtime_error(FormatError("mir", "phi incoming 与前驱边不匹配"));
        }
      }

      for (auto it = pending_copies.rbegin(); it != pending_copies.rend(); ++it) {
        Operand tmp = CreateVReg(machine_func, it->reg_class);
        const int frame_slot =
            it->source_frame_slot >= 0 ? it->source_frame_slot : it->scratch_slot;
        edge_block.Append(Opcode::LoadStack, {tmp, Operand::FrameIndex(frame_slot)});
        edge_block.Append(Opcode::PhiCopy, {it->dst, tmp});
      }

      edge_block.Append(Opcode::B, {Operand::Label(ir_bb->GetName())});
    }
  }
}

void ReorderBlocksForLinearScan(
    MachineFunction& machine_func, const ir::Function& ir_func,
    const std::unordered_map<const ir::BasicBlock*, MachineBasicBlock*>& block_map,
    const EdgeBlockMap& edge_blocks_after_pred) {
  std::vector<MachineBasicBlock*> order;
  order.reserve(machine_func.GetBlocks().size());

  for (const auto& ir_bb : ir_func.GetBlocks()) {
    auto block_it = block_map.find(ir_bb.get());
    if (block_it == block_map.end()) {
      throw std::runtime_error(FormatError("mir", "重排块顺序时缺少原始 MIR 块"));
    }
    order.push_back(block_it->second);
    auto edge_it = edge_blocks_after_pred.find(ir_bb.get());
    if (edge_it != edge_blocks_after_pred.end()) {
      order.insert(order.end(), edge_it->second.begin(), edge_it->second.end());
    }
  }

  auto& blocks = machine_func.GetBlocks();
  auto old_blocks = std::move(blocks);
  std::unordered_map<MachineBasicBlock*, std::unique_ptr<MachineBasicBlock>> pool;
  for (auto& block : old_blocks) {
    pool.emplace(block.get(), std::move(block));
  }

  for (MachineBasicBlock* block : order) {
    auto it = pool.find(block);
    if (it == pool.end()) {
      throw std::runtime_error(FormatError("mir", "重排块顺序时未找到块实体"));
    }
    blocks.push_back(std::move(it->second));
    pool.erase(it);
  }

  for (auto& [_, block] : pool) {
    if (block) blocks.push_back(std::move(block));
  }
}

}  // namespace

std::unique_ptr<MachineModule> LowerToMIR(const ir::Module& module) {
  DefaultContext();
  auto machine_module = std::make_unique<MachineModule>();

  for (const auto& gv : module.GetGlobalVariables()) {
    GlobalVariable mir_gv;
    mir_gv.name = gv->GetName();
    mir_gv.size = GetTypeSize(*gv->GetType()->GetPointedType());
    if (auto* init = gv->GetInitializer()) {
      if (auto* ci = dynamic_cast<ir::ConstantInt*>(init)) {
        mir_gv.init_value = ci->GetValue();
      } else if (auto* cf = dynamic_cast<ir::ConstantFloat*>(init)) {
        float f = cf->GetValue();
        uint32_t bits;
        std::memcpy(&bits, &f, 4);
        mir_gv.init_value = static_cast<int>(bits);
      }
    }
    machine_module->GetGlobals().push_back(mir_gv);
  }

  for (const auto& ir_func : module.GetFunctions()) {
    if (ir_func->GetBlocks().empty()) continue;

    auto machine_func = std::make_unique<MachineFunction>(ir_func->GetName());
    ValueLocMap locs;
    PhiMap block_phis;
    EdgeBlockMap edge_blocks_after_pred;

    std::unordered_map<const ir::BasicBlock*, MachineBasicBlock*> block_map;
    for (const auto& ir_bb : ir_func->GetBlocks()) {
      block_map[ir_bb.get()] = &machine_func->CreateBlock(ir_bb->GetName());
      auto phis = CollectPhis(*ir_bb);
      if (!phis.empty()) {
        block_phis.emplace(ir_bb.get(), phis);
        for (const auto* phi : phis) {
          Operand dst = CreateVReg(*machine_func, GetRegClass(*phi->GetType()));
          RememberVReg(locs, phi, dst);
        }
      }
    }

    auto* entry_ir = ir_func->GetEntry();
    if (!entry_ir) {
      throw std::runtime_error(FormatError("mir", "函数缺少入口块"));
    }
    MaterializeArguments(*ir_func, *machine_func, *block_map.at(entry_ir), locs);

    for (const auto& ir_bb : ir_func->GetBlocks()) {
      auto& machine_bb = *block_map.at(ir_bb.get());
      for (const auto& inst : ir_bb->GetInstructions()) {
        if (dynamic_cast<ir::PhiInst*>(inst.get())) {
          continue;
        }
        LowerInstruction(*inst, *machine_func, machine_bb, locs);
      }
    }

    LowerPhiCopies(*ir_func, *machine_func, block_map, block_phis, locs,
                   edge_blocks_after_pred);
    ReorderBlocksForLinearScan(*machine_func, *ir_func, block_map, edge_blocks_after_pred);

    machine_module->GetFunctions().push_back(std::move(machine_func));
  }

  return machine_module;
}

}  // namespace mir
