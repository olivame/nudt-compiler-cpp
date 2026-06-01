// IR 基本块：
// - 保存指令序列
// - 为后续 CFG 分析预留前驱/后继接口
//
// 当前仍是最小实现：
// - BasicBlock 已纳入 Value 体系，但类型先用 void 占位；
// - 指令追加与 terminator 约束主要在头文件中的 Append 模板里处理；
// - 前驱/后继容器已经预留，但当前项目里还没有分支指令与自动维护逻辑。

#include "ir/IR.h"

#include <algorithm>
#include <utility>

namespace ir {

// 当前 BasicBlock 还没有专门的 label type，因此先用 void 作为占位类型。
BasicBlock::BasicBlock(std::string name)
    : Value(Type::GetVoidType(), std::move(name)) {}

Function* BasicBlock::GetParent() const { return parent_; }

void BasicBlock::SetParent(Function* parent) { parent_ = parent; }

bool BasicBlock::HasTerminator() const {
  return !instructions_.empty() && instructions_.back()->IsTerminator();
}

Instruction* BasicBlock::GetTerminator() const {
  return HasTerminator() ? instructions_.back().get() : nullptr;
}

// 按插入顺序返回块内指令序列。
std::vector<std::unique_ptr<Instruction>>& BasicBlock::GetInstructions() {
  return instructions_;
}

const std::vector<std::unique_ptr<Instruction>>& BasicBlock::GetInstructions()
    const {
  return instructions_;
}

// 前驱/后继接口先保留给后续 CFG 扩展使用。
// 当前最小 IR 中还没有 branch 指令，因此这些列表通常为空。
const std::vector<BasicBlock*>& BasicBlock::GetPredecessors() const {
  return predecessors_;
}

const std::vector<BasicBlock*>& BasicBlock::GetSuccessors() const {
  return successors_;
}

void BasicBlock::EraseInstruction(Instruction* inst) {
  if (!inst) return;
  if (!inst->GetUses().empty()) {
    throw std::runtime_error("BasicBlock::EraseInstruction 不能删除仍被使用的指令: " +
                             inst->GetName());
  }
  auto it = std::find_if(
      instructions_.begin(), instructions_.end(),
      [&](const std::unique_ptr<Instruction>& item) { return item.get() == inst; });
  if (it == instructions_.end()) {
    return;
  }
  for (size_t i = 0; i < (*it)->GetNumOperands(); ++i) {
    if (auto* operand = (*it)->GetOperand(i)) {
      operand->RemoveUse(it->get(), i);
    }
  }
  instructions_.erase(it);
}

void BasicBlock::ClearCFGEdges() {
  predecessors_.clear();
  successors_.clear();
}

void BasicBlock::AddSuccessor(BasicBlock* succ) {
  if (!succ) return;
  if (std::find(successors_.begin(), successors_.end(), succ) == successors_.end()) {
    successors_.push_back(succ);
  }
  if (std::find(succ->predecessors_.begin(), succ->predecessors_.end(), this) ==
      succ->predecessors_.end()) {
    succ->predecessors_.push_back(this);
  }
}

}  // namespace ir
