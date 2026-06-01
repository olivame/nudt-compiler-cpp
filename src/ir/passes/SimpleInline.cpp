#include "ir/IR.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <unordered_map>
#include <vector>

namespace ir {
namespace {

using ValueMap = std::unordered_map<const Value*, Value*>;

Value* Remap(Value* value, const ValueMap& values) {
  auto it = values.find(value);
  return it == values.end() ? value : it->second;
}

bool IsCloneableStraightLineInst(const Instruction& inst) {
  switch (inst.GetOpcode()) {
    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::Mul:
    case Opcode::Div:
    case Opcode::Mod:
    case Opcode::Neg:
    case Opcode::Cmp:
    case Opcode::FCmp:
    case Opcode::Zext:
    case Opcode::SIToFP:
    case Opcode::FPToSI:
      return true;
    default:
      return false;
  }
}

const ReturnInst* GetSimpleReturnBlock(const Function& func,
                                       std::vector<const Instruction*>& body) {
  body.clear();
  if (func.GetBlocks().empty()) return nullptr;

  const BasicBlock* block = nullptr;
  if (func.GetBlocks().size() == 1) {
    block = func.GetBlocks().front().get();
  } else if (func.GetBlocks().size() == 2) {
    const auto* entry = func.GetBlocks().front().get();
    if (!entry || entry->GetInstructions().size() != 1) return nullptr;
    auto* br = dynamic_cast<BranchInst*>(entry->GetInstructions().front().get());
    if (!br) return nullptr;
    block = br->GetDest();
  } else {
    return nullptr;
  }

  if (!block || block->GetInstructions().empty()) return nullptr;
  const auto* ret =
      dynamic_cast<const ReturnInst*>(block->GetInstructions().back().get());
  if (!ret || !ret->GetValue()) return nullptr;

  constexpr size_t kMaxInlineInsts = 12;
  for (size_t i = 0; i + 1 < block->GetInstructions().size(); ++i) {
    const auto* inst = block->GetInstructions()[i].get();
    if (!inst || !IsCloneableStraightLineInst(*inst)) return nullptr;
    body.push_back(inst);
    if (body.size() > kMaxInlineInsts) return nullptr;
  }
  return ret;
}

std::unique_ptr<Instruction> CloneInstruction(const Instruction& inst,
                                              const ValueMap& values,
                                              Context& ctx) {
  const std::string name = inst.GetType()->IsVoid() ? "" : ctx.NextTemp();
  switch (inst.GetOpcode()) {
    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::Mul:
    case Opcode::Div:
    case Opcode::Mod: {
      const auto& bin = static_cast<const BinaryInst&>(inst);
      return std::make_unique<BinaryInst>(
          inst.GetOpcode(), inst.GetType(), Remap(bin.GetLhs(), values),
          Remap(bin.GetRhs(), values), name);
    }
    case Opcode::Neg: {
      const auto& unary = static_cast<const UnaryInst&>(inst);
      return std::make_unique<UnaryInst>(
          inst.GetOpcode(), inst.GetType(), Remap(unary.GetUnaryOperand(), values),
          name);
    }
    case Opcode::Cmp: {
      const auto& cmp = static_cast<const CmpInst&>(inst);
      return std::make_unique<CmpInst>(
          cmp.GetCmpOp(), Remap(cmp.GetLhs(), values), Remap(cmp.GetRhs(), values),
          name);
    }
    case Opcode::FCmp: {
      const auto& cmp = static_cast<const FCmpInst&>(inst);
      return std::make_unique<FCmpInst>(
          cmp.GetCmpOp(), Remap(cmp.GetLhs(), values), Remap(cmp.GetRhs(), values),
          name);
    }
    case Opcode::Zext: {
      const auto& zext = static_cast<const ZextInst&>(inst);
      return std::make_unique<ZextInst>(inst.GetType(), Remap(zext.GetValue(), values),
                                        name);
    }
    case Opcode::SIToFP:
      return std::make_unique<SIToFPInst>(inst.GetType(),
                                          Remap(inst.GetOperand(0), values), name);
    case Opcode::FPToSI:
      return std::make_unique<FPToSIInst>(inst.GetType(),
                                          Remap(inst.GetOperand(0), values), name);
    default:
      return nullptr;
  }
}

bool InlineCall(CallInst& call, Context& ctx) {
  Function* callee = call.GetFunc();
  auto* parent_inst = dynamic_cast<Instruction*>(&call);
  BasicBlock* caller_block = parent_inst ? parent_inst->GetParent() : nullptr;
  if (!callee || !caller_block || callee == caller_block->GetParent()) return false;
  if (callee->GetArgs().size() != call.GetArgs().size()) return false;

  std::vector<const Instruction*> body;
  const ReturnInst* ret = GetSimpleReturnBlock(*callee, body);
  if (!ret) return false;

  ValueMap values;
  for (size_t i = 0; i < callee->GetArgs().size(); ++i) {
    values[callee->GetArgs()[i].get()] = call.GetArgs()[i];
  }

  std::vector<std::unique_ptr<Instruction>> clones;
  clones.reserve(body.size());
  for (const auto* inst : body) {
    auto clone = CloneInstruction(*inst, values, ctx);
    if (!clone) return false;
    auto* cloned_value = clone.get();
    clone->SetParent(caller_block);
    values[inst] = cloned_value;
    clones.push_back(std::move(clone));
  }

  Value* replacement = Remap(ret->GetValue(), values);
  call.ReplaceAllUsesWith(replacement);

  auto& instructions = caller_block->GetInstructions();
  auto it = std::find_if(
      instructions.begin(), instructions.end(),
      [&](const std::unique_ptr<Instruction>& item) { return item.get() == &call; });
  if (it == instructions.end()) return false;
  instructions.insert(it, std::make_move_iterator(clones.begin()),
                      std::make_move_iterator(clones.end()));
  caller_block->EraseInstruction(&call);
  return true;
}

bool InlineOne(Module& module) {
  for (const auto& func_ptr : module.GetFunctions()) {
    auto* func = func_ptr.get();
    if (!func) continue;
    for (const auto& block_ptr : func->GetBlocks()) {
      auto* block = block_ptr.get();
      if (!block) continue;
      std::vector<CallInst*> calls;
      for (const auto& inst : block->GetInstructions()) {
        if (auto* call = dynamic_cast<CallInst*>(inst.get())) {
          calls.push_back(call);
        }
      }
      for (auto* call : calls) {
        if (InlineCall(*call, module.GetContext())) return true;
      }
    }
  }
  return false;
}

}  // namespace

void RunSimpleInline(Module& module) {
  constexpr int kMaxInlineRounds = 64;
  for (int i = 0; i < kMaxInlineRounds; ++i) {
    if (!InlineOne(module)) return;
  }
}

}  // namespace ir
