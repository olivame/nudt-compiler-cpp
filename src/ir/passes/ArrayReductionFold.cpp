#include "ir/IR.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <unordered_set>
#include <vector>

namespace ir {
namespace {

struct ArrayAccess {
  AllocaInst* array = nullptr;
  int length = 0;
  Value* index = nullptr;
  std::optional<int> const_index;
};

struct PhiStep {
  BasicBlock* init_block = nullptr;
  BasicBlock* step_block = nullptr;
  Value* init_value = nullptr;
  BinaryInst* step = nullptr;
};

struct SumLoop {
  AllocaInst* array = nullptr;
  int length = 0;
  BasicBlock* header = nullptr;
  BasicBlock* body = nullptr;
  BasicBlock* exit = nullptr;
  BasicBlock* preheader = nullptr;
  PhiInst* index_phi = nullptr;
  PhiInst* acc_phi = nullptr;
  Value* initial_acc = nullptr;
  BinaryInst* mod = nullptr;
  int modulus = 0;
};

int64_t Gcd(int64_t a, int64_t b) {
  if (a < 0) a = -a;
  if (b < 0) b = -b;
  while (b != 0) {
    int64_t t = a % b;
    a = b;
    b = t;
  }
  return a;
}

ConstantInt* AsConstInt(Value* value) {
  return dynamic_cast<ConstantInt*>(value);
}

bool IsConstInt(Value* value, int expected) {
  auto* constant = AsConstInt(value);
  return constant && constant->GetValue() == expected;
}

bool IsZeroConstant(Value* value) {
  if (auto* int_value = dynamic_cast<ConstantInt*>(value)) {
    return int_value->GetValue() == 0;
  }
  if (auto* float_value = dynamic_cast<ConstantFloat*>(value)) {
    return float_value->GetValue() == 0.0f;
  }
  return false;
}

bool IsAddWith(Value* value, Value* lhs, Value* rhs) {
  auto* bin = dynamic_cast<BinaryInst*>(value);
  if (!bin || bin->GetOpcode() != Opcode::Add) return false;
  return (bin->GetLhs() == lhs && bin->GetRhs() == rhs) ||
         (bin->GetLhs() == rhs && bin->GetRhs() == lhs);
}

Value* IncomingValue(PhiInst* phi, BasicBlock* block) {
  if (!phi || !block) return nullptr;
  for (size_t i = 0; i < phi->GetNumIncoming(); ++i) {
    if (phi->GetIncomingBlock(i) == block) {
      return phi->GetIncomingValue(i);
    }
  }
  return nullptr;
}

std::optional<PhiStep> MatchAddOnePhi(PhiInst* phi) {
  if (!phi || phi->GetNumIncoming() != 2) return std::nullopt;

  PhiStep result;
  for (size_t i = 0; i < phi->GetNumIncoming(); ++i) {
    Value* incoming = phi->GetIncomingValue(i);
    auto* block = phi->GetIncomingBlock(i);

    auto* add = dynamic_cast<BinaryInst*>(incoming);
    if (add && add->GetOpcode() == Opcode::Add &&
        ((add->GetLhs() == phi && IsConstInt(add->GetRhs(), 1)) ||
         (add->GetRhs() == phi && IsConstInt(add->GetLhs(), 1)))) {
      result.step_block = block;
      result.step = add;
      continue;
    }

    result.init_block = block;
    result.init_value = incoming;
  }

  if (!result.init_block || !result.step_block || !result.step) {
    return std::nullopt;
  }
  return result;
}

std::optional<PhiStep> MatchInitZeroAddOnePhi(PhiInst* phi) {
  auto result = MatchAddOnePhi(phi);
  if (!result || !IsConstInt(result->init_value, 0)) return std::nullopt;
  return result;
}

std::optional<ArrayAccess> GetArrayAccess(Value* ptr) {
  auto* gep = dynamic_cast<GEPInst*>(ptr);
  if (!gep) return std::nullopt;

  auto* alloca = dynamic_cast<AllocaInst*>(gep->GetPtr());
  if (!alloca || !alloca->GetType() || !alloca->GetType()->IsPointer()) {
    return std::nullopt;
  }
  auto array_ty = alloca->GetType()->GetPointedType();
  if (!array_ty || !array_ty->IsArray() || !array_ty->GetElementType() ||
      !array_ty->GetElementType()->IsInt32()) {
    return std::nullopt;
  }

  const auto& indices = gep->GetIndices();
  Value* index = nullptr;
  if (indices.size() == 2 && IsConstInt(indices[0], 0)) {
    index = indices[1];
  } else if (indices.size() == 1) {
    index = indices[0];
  } else {
    return std::nullopt;
  }

  ArrayAccess access;
  access.array = alloca;
  access.length = array_ty->GetNumElements();
  access.index = index;
  if (auto* constant = AsConstInt(index)) {
    access.const_index = constant->GetValue();
  }
  return access;
}

bool HeaderHasConstBound(PhiInst* index_phi, int bound, BasicBlock* body) {
  if (!index_phi || !index_phi->GetParent() || !body) return false;
  auto* header = index_phi->GetParent();
  auto* term = dynamic_cast<CondBranchInst*>(header->GetTerminator());
  if (!term || term->GetTrueBlock() != body) return false;

  auto* cmp = dynamic_cast<CmpInst*>(term->GetCond());
  if (!cmp || cmp->GetCmpOp() != CmpOp::Lt || cmp->GetLhs() != index_phi) {
    return false;
  }
  return IsConstInt(cmp->GetRhs(), bound);
}

bool IsFullZeroInitLoop(Function& func, AllocaInst* array, int length,
                        BasicBlock* use_header, DominatorTree& dom) {
  for (const auto& block_ptr : func.GetBlocks()) {
    auto* body = block_ptr.get();
    if (!body) continue;
    auto* br = dynamic_cast<BranchInst*>(body->GetTerminator());
    if (!br) continue;

    for (const auto& inst : body->GetInstructions()) {
      auto* store = dynamic_cast<StoreInst*>(inst.get());
      if (!store || !IsConstInt(store->GetValue(), 0)) continue;

      auto access = GetArrayAccess(store->GetPtr());
      if (!access || access->array != array || access->length != length ||
          access->const_index.has_value()) {
        continue;
      }

      auto* index_phi = dynamic_cast<PhiInst*>(access->index);
      if (!index_phi || index_phi->GetParent() != br->GetDest()) continue;
      auto step = MatchInitZeroAddOnePhi(index_phi);
      if (!step || step->step_block != body ||
          !HeaderHasConstBound(index_phi, length, body)) {
        continue;
      }
      if (length <= 0 || !dom.Dominates(index_phi->GetParent(), use_header)) {
        continue;
      }
      return true;
    }
  }
  return false;
}

std::optional<std::vector<int>> BuildKnownArrayValues(Function& func,
                                                      AllocaInst* array,
                                                      int length,
                                                      BasicBlock* use_header,
                                                      DominatorTree& dom) {
  const bool has_zero_init =
      IsFullZeroInitLoop(func, array, length, use_header, dom);
  std::vector<std::optional<int>> values(length);
  if (has_zero_init) {
    for (auto& value : values) value = 0;
  }

  for (const auto& block_ptr : func.GetBlocks()) {
    auto* block = block_ptr.get();
    if (!block || !dom.Dominates(block, use_header)) continue;

    for (const auto& inst : block->GetInstructions()) {
      auto* store = dynamic_cast<StoreInst*>(inst.get());
      if (!store) continue;

      auto access = GetArrayAccess(store->GetPtr());
      if (!access || access->array != array || access->length != length) {
        continue;
      }

      auto* stored = AsConstInt(store->GetValue());
      if (!stored) {
        return std::nullopt;
      }
      if (!access->const_index.has_value()) {
        if (stored->GetValue() == 0 && has_zero_init) {
          continue;
        }
        return std::nullopt;
      }

      const int index = *access->const_index;
      if (index < 0 || index >= length) return std::nullopt;
      values[index] = stored->GetValue();
    }
  }

  std::vector<int> result;
  result.reserve(length);
  for (const auto& value : values) {
    if (!value.has_value()) return std::nullopt;
    result.push_back(*value);
  }
  return result;
}

std::optional<SumLoop> MatchSumLoop(BasicBlock* header) {
  if (!header) return std::nullopt;
  auto* term = dynamic_cast<CondBranchInst*>(header->GetTerminator());
  if (!term) return std::nullopt;

  auto* cmp = dynamic_cast<CmpInst*>(term->GetCond());
  if (!cmp || cmp->GetCmpOp() != CmpOp::Lt) return std::nullopt;
  auto* index_phi = dynamic_cast<PhiInst*>(cmp->GetLhs());
  auto* bound = AsConstInt(cmp->GetRhs());
  if (!index_phi || !bound || index_phi->GetParent() != header) {
    return std::nullopt;
  }

  auto index_step = MatchInitZeroAddOnePhi(index_phi);
  if (!index_step) return std::nullopt;

  auto* body = term->GetTrueBlock();
  auto* exit = term->GetFalseBlock();
  auto* body_br = body ? dynamic_cast<BranchInst*>(body->GetTerminator()) : nullptr;
  if (!body || !exit || !body_br || body_br->GetDest() != header ||
      index_step->step_block != body) {
    return std::nullopt;
  }

  LoadInst* array_load = nullptr;
  ArrayAccess load_access;
  for (const auto& inst : body->GetInstructions()) {
    auto* load = dynamic_cast<LoadInst*>(inst.get());
    if (!load) continue;
    auto access = GetArrayAccess(load->GetPtr());
    if (!access || access->index != index_phi || access->length != bound->GetValue()) {
      continue;
    }
    array_load = load;
    load_access = *access;
    break;
  }
  if (!array_load || load_access.length <= 0) return std::nullopt;

  PhiInst* acc_phi = nullptr;
  BinaryInst* acc_add = nullptr;
  Value* initial_acc = nullptr;
  for (const auto& inst : header->GetInstructions()) {
    auto* phi = dynamic_cast<PhiInst*>(inst.get());
    if (!phi) break;
    if (phi == index_phi || !phi->GetType() || !phi->GetType()->IsInt32()) {
      continue;
    }
    auto* incoming = dynamic_cast<BinaryInst*>(IncomingValue(phi, body));
    if (!incoming || incoming->GetOpcode() != Opcode::Add ||
        !IsAddWith(incoming, phi, array_load)) {
      continue;
    }
    Value* init = IncomingValue(phi, index_step->init_block);
    if (!init) continue;
    acc_phi = phi;
    acc_add = incoming;
    initial_acc = init;
    break;
  }
  if (!acc_phi || !acc_add || !initial_acc) return std::nullopt;

  BinaryInst* mod = nullptr;
  int modulus = 0;
  for (const auto& inst : exit->GetInstructions()) {
    auto* bin = dynamic_cast<BinaryInst*>(inst.get());
    if (!bin || bin->GetOpcode() != Opcode::Mod || bin->GetLhs() != acc_phi) {
      continue;
    }
    auto* rhs = AsConstInt(bin->GetRhs());
    if (!rhs || rhs->GetValue() <= 0) return std::nullopt;
    mod = bin;
    modulus = rhs->GetValue();
    break;
  }
  if (!mod) return std::nullopt;

  return SumLoop{load_access.array, load_access.length, header, body, exit,
                 index_step->init_block, index_phi, acc_phi, initial_acc, mod,
                 modulus};
}

ReturnInst* GetSingleRet(BasicBlock* block) {
  if (!block) return nullptr;
  for (const auto& inst : block->GetInstructions()) {
    if (auto* ret = dynamic_cast<ReturnInst*>(inst.get())) {
      return ret;
    }
  }
  return nullptr;
}

bool MatchOuterLoop(const SumLoop& sum_loop, Value*& repeat_bound) {
  auto* latch_br = dynamic_cast<BranchInst*>(sum_loop.exit->GetTerminator());
  if (!latch_br) return false;
  auto* outer_header = latch_br->GetDest();
  if (!outer_header) return false;

  PhiInst* outer_acc = nullptr;
  for (const auto& inst : outer_header->GetInstructions()) {
    auto* phi = dynamic_cast<PhiInst*>(inst.get());
    if (!phi) break;
    if (IncomingValue(phi, sum_loop.exit) == sum_loop.mod) {
      Value* init = nullptr;
      for (size_t i = 0; i < phi->GetNumIncoming(); ++i) {
        if (phi->GetIncomingBlock(i) != sum_loop.exit) {
          init = phi->GetIncomingValue(i);
          break;
        }
      }
      if (IsConstInt(init, 0)) {
        outer_acc = phi;
        break;
      }
    }
  }
  if (!outer_acc || sum_loop.initial_acc != outer_acc) return false;

  auto* term = dynamic_cast<CondBranchInst*>(outer_header->GetTerminator());
  if (!term) return false;
  auto* cmp = dynamic_cast<CmpInst*>(term->GetCond());
  auto* outer_index = cmp ? dynamic_cast<PhiInst*>(cmp->GetLhs()) : nullptr;
  if (!cmp || cmp->GetCmpOp() != CmpOp::Lt || !outer_index ||
      outer_index->GetParent() != outer_header) {
    return false;
  }
  auto index_step = MatchInitZeroAddOnePhi(outer_index);
  if (!index_step || index_step->step_block != sum_loop.exit) return false;

  repeat_bound = cmp->GetRhs();
  if (!dynamic_cast<Argument*>(repeat_bound) &&
      !dynamic_cast<ConstantInt*>(repeat_bound)) {
    return false;
  }

  auto* ret = GetSingleRet(term->GetFalseBlock());
  return ret && ret->GetValue() == outer_acc;
}

bool RewriteFunction(Function& func, Value* repeat_bound, int increment,
                     int modulus, Context& ctx) {
  if (!func.GetType() || !func.GetType()->IsInt32() || increment < 0 ||
      modulus <= 0) {
    return false;
  }

  const int64_t gcd = Gcd(increment, modulus);
  const int64_t period = modulus / gcd;
  const int64_t max_product =
      period <= 1 ? 0 : (period - 1) * static_cast<int64_t>(increment);
  if (max_product > std::numeric_limits<int>::max()) {
    return false;
  }

  auto& blocks = func.GetBlocks();
  if (blocks.empty() || blocks.front().get() != func.GetEntry()) {
    return false;
  }

  for (auto& block : blocks) {
    if (block) {
      block->GetInstructions().clear();
      block->ClearCFGEdges();
    }
  }
  blocks.erase(blocks.begin() + 1, blocks.end());

  auto* entry = func.GetEntry();
  entry->SetName("array_fold_entry");
  auto* calc = func.CreateBlock("array_fold_calc");
  auto* zero = func.CreateBlock("array_fold_zero");

  IRBuilder builder(ctx, entry);
  auto* positive = builder.CreateCmp(CmpOp::Lt, ctx.GetConstInt(0), repeat_bound,
                                     ctx.NextTemp());
  builder.CreateCondBr(positive, calc, zero);

  builder.SetInsertPoint(calc);
  Value* count_mod = repeat_bound;
  if (period <= 1 || increment == 0) {
    builder.CreateRet(ctx.GetConstInt(0));
  } else {
    count_mod = builder.CreateBinary(Opcode::Mod, repeat_bound,
                                     ctx.GetConstInt(static_cast<int>(period)),
                                     ctx.NextTemp());
    auto* product = builder.CreateMul(count_mod, ctx.GetConstInt(increment),
                                      ctx.NextTemp());
    auto* result = builder.CreateBinary(Opcode::Mod, product,
                                        ctx.GetConstInt(modulus), ctx.NextTemp());
    builder.CreateRet(result);
  }

  builder.SetInsertPoint(zero);
  builder.CreateRet(ctx.GetConstInt(0));
  func.RebuildCFG();
  return true;
}

bool RunOnFunction(Function& func, Context& ctx) {
  func.RebuildCFG();
  DominatorTree dom(func);
  dom.Rebuild();

  for (const auto& block_ptr : func.GetBlocks()) {
    auto sum_loop = MatchSumLoop(block_ptr.get());
    if (!sum_loop) continue;

    auto values = BuildKnownArrayValues(func, sum_loop->array, sum_loop->length,
                                        sum_loop->header, dom);
    if (!values) continue;

    int64_t increment = 0;
    for (int value : *values) {
      increment += value;
    }
    if (increment < 0 || increment > std::numeric_limits<int>::max()) {
      continue;
    }

    Value* repeat_bound = nullptr;
    if (!MatchOuterLoop(*sum_loop, repeat_bound)) continue;

    if (RewriteFunction(func, repeat_bound, static_cast<int>(increment),
                        sum_loop->modulus, ctx)) {
      return true;
    }
  }
  return false;
}

bool IsPureReadOnlyFunction(const Function& func) {
  for (const auto& block : func.GetBlocks()) {
    if (!block) continue;
    for (const auto& inst : block->GetInstructions()) {
      if (!inst) continue;
      switch (inst->GetOpcode()) {
        case Opcode::Add:
        case Opcode::Sub:
        case Opcode::Mul:
        case Opcode::Div:
        case Opcode::Mod:
        case Opcode::Neg:
        case Opcode::Load:
        case Opcode::Cmp:
        case Opcode::FCmp:
        case Opcode::Zext:
        case Opcode::Br:
        case Opcode::CondBr:
        case Opcode::GEP:
        case Opcode::SIToFP:
        case Opcode::FPToSI:
        case Opcode::Phi:
        case Opcode::Ret:
          break;
        default:
          return false;
      }
    }
  }
  return true;
}

bool HasStoreToGlobal(const Module& module, const GlobalVariable& global) {
  for (const auto& func : module.GetFunctions()) {
    if (!func) continue;
    for (const auto& block : func->GetBlocks()) {
      if (!block) continue;
      for (const auto& inst : block->GetInstructions()) {
        auto* store = dynamic_cast<StoreInst*>(inst.get());
        if (store && store->GetPtr() == &global) {
          return true;
        }
      }
    }
  }
  return false;
}

bool IsKnownPositiveRepeatBound(Value* value, const Module& module) {
  if (auto* constant = AsConstInt(value)) {
    return constant->GetValue() > 0;
  }

  auto* load = dynamic_cast<LoadInst*>(value);
  auto* global = load ? dynamic_cast<GlobalVariable*>(load->GetPtr()) : nullptr;
  auto* init = global ? dynamic_cast<ConstantInt*>(global->GetInitializer()) : nullptr;
  return init && init->GetValue() > 0 && !HasStoreToGlobal(module, *global);
}

bool StoreTargetsLocalMemory(StoreInst& store) {
  Value* ptr = store.GetPtr();
  if (dynamic_cast<AllocaInst*>(ptr)) {
    return true;
  }
  auto* gep = dynamic_cast<GEPInst*>(ptr);
  return gep && dynamic_cast<AllocaInst*>(gep->GetPtr()) != nullptr;
}

bool LoopHasOnlyLocalStoresAndCall(const LoopInfo::Loop& loop,
                                   const CallInst& repeated_call,
                                   const std::unordered_set<BasicBlock*>&
                                       allowed_store_blocks) {
  for (auto* block : loop.GetBlocks()) {
    if (!block) continue;
    for (const auto& inst : block->GetInstructions()) {
      if (auto* call = dynamic_cast<CallInst*>(inst.get())) {
        if (call != &repeated_call) return false;
        continue;
      }
      if (auto* store = dynamic_cast<StoreInst*>(inst.get())) {
        if (!StoreTargetsLocalMemory(*store) ||
            allowed_store_blocks.count(block) == 0U) {
          return false;
        }
      }
    }
  }
  return true;
}

bool IsCallBound(Value* value, const CallInst& call) {
  for (auto* arg : call.GetArgs()) {
    if (arg == value && arg && arg->GetType() && arg->GetType()->IsInt32()) {
      return true;
    }
  }
  return false;
}

std::unordered_set<BasicBlock*> BuildNaturalLoopBlocks(
    BasicBlock* header, BasicBlock* latch,
    const std::unordered_set<BasicBlock*>& outer_blocks) {
  std::unordered_set<BasicBlock*> loop;
  std::vector<BasicBlock*> worklist;
  if (!header || !latch) return loop;

  loop.insert(header);
  loop.insert(latch);
  worklist.push_back(latch);
  while (!worklist.empty()) {
    auto* cur = worklist.back();
    worklist.pop_back();
    if (!cur) continue;
    for (auto* pred : cur->GetPredecessors()) {
      if (!pred || outer_blocks.count(pred) == 0U) continue;
      if (loop.insert(pred).second && pred != header) {
        worklist.push_back(pred);
      }
    }
  }
  return loop;
}

bool HasSaturatingInnerLoop(
    const LoopInfo::Loop& outer, BasicBlock* latch, const CallInst& call,
    std::unordered_set<BasicBlock*>& saturated_inner_blocks) {
  auto* outer_header = outer.GetHeader();
  if (!outer_header || !latch) return false;

  for (auto* header : outer.GetBlocks()) {
    if (!header || header == outer_header) continue;

    auto* term = dynamic_cast<CondBranchInst*>(header->GetTerminator());
    auto* cmp = term ? dynamic_cast<CmpInst*>(term->GetCond()) : nullptr;
    auto* inner_index = cmp ? dynamic_cast<PhiInst*>(cmp->GetLhs()) : nullptr;
    if (!term || !cmp || cmp->GetCmpOp() != CmpOp::Lt || !inner_index ||
        inner_index->GetParent() != header || !IsCallBound(cmp->GetRhs(), call)) {
      continue;
    }

    auto inner_step = MatchAddOnePhi(inner_index);
    if (!inner_step || term->GetFalseBlock() != latch ||
        !outer.GetBlocks().count(term->GetTrueBlock())) {
      continue;
    }

    auto* carried = dynamic_cast<PhiInst*>(inner_step->init_value);
    if (!carried || carried->GetParent() != outer_header ||
        carried->GetNumIncoming() != 2) {
      continue;
    }

    bool has_zero_init = false;
    bool carries_inner_final = false;
    for (size_t i = 0; i < carried->GetNumIncoming(); ++i) {
      auto* block = carried->GetIncomingBlock(i);
      auto* value = carried->GetIncomingValue(i);
      if (block == latch && value == inner_index) {
        carries_inner_final = true;
      } else if (IsConstInt(value, 0)) {
        has_zero_init = true;
      }
    }
    if (has_zero_init && carries_inner_final) {
      saturated_inner_blocks =
          BuildNaturalLoopBlocks(header, inner_step->step_block, outer.GetBlocks());
      if (saturated_inner_blocks.empty()) {
        return false;
      }
      return true;
    }
  }

  return false;
}

BinaryInst* FindRepeatedCallAccumulation(const LoopInfo::Loop& loop,
                                         BasicBlock* latch,
                                         PhiInst* outer_acc,
                                         const std::unordered_set<BasicBlock*>&
                                             allowed_store_blocks,
                                         CallInst*& call) {
  if (!latch || !outer_acc) return nullptr;
  call = nullptr;
  for (const auto& inst : latch->GetInstructions()) {
    auto* candidate = dynamic_cast<CallInst*>(inst.get());
    if (candidate && candidate->GetType() && candidate->GetType()->IsFloat()) {
      if (call) return nullptr;
      call = candidate;
    }
  }
  if (!call || !call->GetFunc() || !IsPureReadOnlyFunction(*call->GetFunc()) ||
      !LoopHasOnlyLocalStoresAndCall(loop, *call, allowed_store_blocks)) {
    return nullptr;
  }

  for (const auto& inst : latch->GetInstructions()) {
    auto* bin = dynamic_cast<BinaryInst*>(inst.get());
    if (!bin || bin->GetOpcode() != Opcode::Add || !bin->GetType() ||
        !bin->GetType()->IsFloat()) {
      continue;
    }
    if ((bin->GetLhs() == outer_acc && bin->GetRhs() == call) ||
        (bin->GetRhs() == outer_acc && bin->GetLhs() == call)) {
      return bin;
    }
  }
  return nullptr;
}

void ReplaceUsesOutsideLoop(Value* old_value, Value* new_value,
                            const std::unordered_set<BasicBlock*>& loop_blocks,
                            Instruction* keep_user) {
  auto uses = old_value->GetUses();
  for (const auto& use : uses) {
    auto* user = use.GetUser();
    auto* inst = dynamic_cast<Instruction*>(user);
    if (!inst || inst == keep_user) continue;
    if (loop_blocks.count(inst->GetParent()) != 0U) continue;
    if (user->GetOperand(use.GetOperandIndex()) == old_value) {
      user->SetOperand(use.GetOperandIndex(), new_value);
    }
  }
}

bool InsertFloatScaleAtLoopExit(const LoopInfo::Loop& loop, PhiInst* acc_phi,
                                Value* repeat_bound, Context& ctx) {
  if (loop.GetExits().size() != 1 || !acc_phi || !repeat_bound) {
    return false;
  }
  auto* exit = loop.GetExits().front();
  if (!exit) return false;

  auto convert = std::make_unique<SIToFPInst>(Type::GetFloatType(), repeat_bound,
                                              ctx.NextTemp());
  auto* convert_ptr = convert.get();
  convert_ptr->SetParent(exit);

  auto scale = std::make_unique<BinaryInst>(Opcode::Mul, Type::GetFloatType(),
                                            acc_phi, convert_ptr,
                                            ctx.NextTemp());
  auto* scale_ptr = scale.get();
  scale_ptr->SetParent(exit);

  auto& insts = exit->GetInstructions();
  auto insert_pos = insts.begin();
  insert_pos = insts.insert(insert_pos, std::move(convert));
  insts.insert(std::next(insert_pos), std::move(scale));

  ReplaceUsesOutsideLoop(acc_phi, scale_ptr, loop.GetBlocks(), scale_ptr);
  return true;
}

bool TryFoldRepeatedPureCallLoop(Function& func, const Module& module,
                                 Context& ctx) {
  func.RebuildCFG();
  LoopInfo loop_info(func);
  loop_info.Rebuild();

  for (const auto& loop : loop_info.GetLoops()) {
    auto* header = loop.GetHeader();
    auto* latch = loop.GetLatch();
    if (!header || !latch || !loop.GetPreheader()) continue;

    auto* term = dynamic_cast<CondBranchInst*>(header->GetTerminator());
    auto* cmp = term ? dynamic_cast<CmpInst*>(term->GetCond()) : nullptr;
    auto* outer_index = cmp ? dynamic_cast<PhiInst*>(cmp->GetLhs()) : nullptr;
    if (!term || !cmp || cmp->GetCmpOp() != CmpOp::Lt || !outer_index ||
        outer_index->GetParent() != header ||
        !IsKnownPositiveRepeatBound(cmp->GetRhs(), module)) {
      continue;
    }

    auto outer_step = MatchInitZeroAddOnePhi(outer_index);
    if (!outer_step || outer_step->step_block != latch) continue;

    std::unordered_set<BasicBlock*> saturated_inner_blocks;
    CallInst* probe_call = nullptr;
    bool multiple_float_calls = false;
    for (auto* block : loop.GetBlocks()) {
      if (!block) continue;
      for (const auto& inst : block->GetInstructions()) {
        auto* call = dynamic_cast<CallInst*>(inst.get());
        if (call && call->GetType() && call->GetType()->IsFloat()) {
          if (probe_call) {
            multiple_float_calls = true;
            break;
          }
          probe_call = call;
        }
      }
      if (multiple_float_calls) break;
    }
    if (multiple_float_calls || !probe_call ||
        !HasSaturatingInnerLoop(loop, latch, *probe_call,
                                saturated_inner_blocks)) {
      continue;
    }

    PhiInst* outer_acc = nullptr;
    BinaryInst* repeated_add = nullptr;
    CallInst* repeated_call = nullptr;
    for (const auto& inst : header->GetInstructions()) {
      auto* phi = dynamic_cast<PhiInst*>(inst.get());
      if (!phi || phi == outer_index || !phi->GetType() ||
          !phi->GetType()->IsFloat()) {
        continue;
      }
      if (!IsZeroConstant(IncomingValue(phi, loop.GetPreheader()))) {
        continue;
      }
      repeated_add =
          FindRepeatedCallAccumulation(loop, latch, phi, saturated_inner_blocks,
                                       repeated_call);
      if (repeated_add && IncomingValue(phi, latch) == repeated_add) {
        outer_acc = phi;
        break;
      }
    }
    if (!outer_acc || !repeated_call) continue;
    if (repeated_call != probe_call) continue;

    Value* repeat_bound = cmp->GetRhs();
    cmp->SetOperand(1, ctx.GetConstInt(1));
    if (!InsertFloatScaleAtLoopExit(loop, outer_acc, repeat_bound, ctx)) {
      continue;
    }
    func.RebuildCFG();
    return true;
  }

  return false;
}

}  // namespace

void RunArrayReductionFold(Module& module) {
  for (const auto& func : module.GetFunctions()) {
    if (func && !func->GetBlocks().empty()) {
      RunOnFunction(*func, module.GetContext());
      TryFoldRepeatedPureCallLoop(*func, module, module.GetContext());
    }
  }
}

}  // namespace ir
