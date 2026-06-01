#include "ir/IR.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace ir {
namespace {

template <typename T>
void PushUnique(std::vector<T>& items, T value) {
  if (std::find(items.begin(), items.end(), value) == items.end()) {
    items.push_back(value);
  }
}

}  // namespace

LoopInfo::LoopInfo(Function& func) : func_(func) {}

void LoopInfo::AddLoopBlock(BasicBlock* block, LoopInfo::Loop& loop,
                            std::vector<BasicBlock*>& worklist) const {
  if (block && loop.blocks_.insert(block).second) {
    worklist.push_back(block);
  }
}

LoopInfo::Loop LoopInfo::BuildNaturalLoop(BasicBlock* header,
                                          BasicBlock* latch) const {
  LoopInfo::Loop loop;
  loop.header_ = header;
  loop.latch_ = latch;
  loop.blocks_.insert(header);

  std::vector<BasicBlock*> worklist;
  AddLoopBlock(latch, loop, worklist);
  while (!worklist.empty()) {
    auto* block = worklist.back();
    worklist.pop_back();
    for (auto* pred : block->GetPredecessors()) {
      if (pred != header) {
        AddLoopBlock(pred, loop, worklist);
      }
    }
  }
  return loop;
}

void LoopInfo::SelectPreheader(LoopInfo::Loop& loop) const {
  std::vector<BasicBlock*> outside_preds;
  for (auto* pred : loop.header_->GetPredecessors()) {
    if (loop.blocks_.count(pred) == 0U) {
      outside_preds.push_back(pred);
    }
  }
  if (outside_preds.size() != 1) {
    return;
  }

  auto* preheader = outside_preds.front();
  auto* br = dynamic_cast<BranchInst*>(preheader->GetTerminator());
  if (br && br->GetDest() == loop.header_) {
    loop.preheader_ = preheader;
  }
}

void LoopInfo::CollectExits(LoopInfo::Loop& loop) const {
  for (auto* block : loop.blocks_) {
    for (auto* succ : block->GetSuccessors()) {
      if (loop.blocks_.count(succ) == 0U) {
        PushUnique(loop.exits_, succ);
      }
    }
  }
}

void LoopInfo::Rebuild() {
  func_.RebuildCFG();
  loops_.clear();

  DominatorTree dom_tree(func_);
  dom_tree.Rebuild();

  std::vector<std::pair<BasicBlock*, BasicBlock*>> seen_edges;
  for (const auto& block_ptr : func_.GetBlocks()) {
    auto* latch = block_ptr.get();
    if (!latch) {
      continue;
    }
    for (auto* succ : latch->GetSuccessors()) {
      if (!succ || !dom_tree.Dominates(succ, latch)) {
        continue;
      }

      auto edge = std::make_pair(succ, latch);
      if (std::find(seen_edges.begin(), seen_edges.end(), edge) !=
          seen_edges.end()) {
        continue;
      }
      seen_edges.push_back(edge);

      auto loop = BuildNaturalLoop(succ, latch);
      SelectPreheader(loop);
      CollectExits(loop);
      loops_.push_back(std::move(loop));
    }
  }

  std::sort(loops_.begin(), loops_.end(),
            [](const Loop& lhs, const Loop& rhs) {
              return lhs.GetBlocks().size() < rhs.GetBlocks().size();
            });
}

}  // namespace ir
