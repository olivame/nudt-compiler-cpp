// IR Function：
// - 保存参数列表、基本块列表
// - 记录函数属性/元信息（按需要扩展）
#include "ir/IR.h"

#include <algorithm>
#include <stdexcept>
#include <vector>

namespace ir {

Function::Function(std::string name, std::shared_ptr<Type> ret_type)
    : Value(std::move(ret_type), std::move(name)) {}

BasicBlock* Function::CreateBlock(const std::string& name) {
  auto block = std::make_unique<BasicBlock>(name);
  auto* ptr = block.get();
  ptr->SetParent(this);
  blocks_.push_back(std::move(block));
  if (!entry_) {
    entry_ = ptr;
  }
  return ptr;
}

BasicBlock* Function::GetEntry() { return entry_; }

const BasicBlock* Function::GetEntry() const { return entry_; }

std::vector<std::unique_ptr<BasicBlock>>& Function::GetBlocks() { return blocks_; }

const std::vector<std::unique_ptr<BasicBlock>>& Function::GetBlocks() const {
  return blocks_;
}

void Function::EraseBlock(BasicBlock* block) {
  if (!block) return;
  auto it = std::find_if(
      blocks_.begin(), blocks_.end(),
      [&](const std::unique_ptr<BasicBlock>& item) { return item.get() == block; });
  if (it == blocks_.end()) {
    return;
  }
  if (entry_ == block) {
    throw std::runtime_error("Function::EraseBlock 不能删除入口基本块");
  }

  std::vector<Instruction*> instructions;
  instructions.reserve(block->GetInstructions().size());
  for (const auto& inst : block->GetInstructions()) {
    instructions.push_back(inst.get());
  }
  for (auto rit = instructions.rbegin(); rit != instructions.rend(); ++rit) {
    block->EraseInstruction(*rit);
  }
  if (!block->GetUses().empty()) {
    throw std::runtime_error("Function::EraseBlock 不能删除仍被引用的基本块: " +
                             block->GetName());
  }
  blocks_.erase(it);
}

void Function::RebuildCFG() {
  for (auto& block : blocks_) {
    block->ClearCFGEdges();
  }

  for (auto& block : blocks_) {
    auto* terminator = block->GetTerminator();
    if (!terminator) {
      continue;
    }
    switch (terminator->GetOpcode()) {
      case Opcode::Br: {
        auto* br = static_cast<BranchInst*>(terminator);
        block->AddSuccessor(br->GetDest());
        break;
      }
      case Opcode::CondBr: {
        auto* cbr = static_cast<CondBranchInst*>(terminator);
        block->AddSuccessor(cbr->GetTrueBlock());
        block->AddSuccessor(cbr->GetFalseBlock());
        break;
      }
      default:
        break;
    }
  }
}

Argument* Function::AddArgument(std::shared_ptr<Type> ty, std::string name) {
  auto arg = std::make_unique<Argument>(std::move(ty), std::move(name), this, args_.size());
  auto* ptr = arg.get();
  args_.push_back(std::move(arg));
  return ptr;
}

const std::vector<std::unique_ptr<Argument>>& Function::GetArgs() const {
  return args_;
}

}  // namespace ir
