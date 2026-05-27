// 支配树分析：
// - 构建/查询 Dominator Tree 及相关关系
// - 为 mem2reg、CFG 优化与循环分析提供基础能力

#include "ir/IR.h"

#include <algorithm>

namespace ir {
namespace {

template <typename T>
void PushUnique(std::vector<T>& items, T value) {
  if (std::find(items.begin(), items.end(), value) == items.end()) {
    items.push_back(value);
  }
}

}  // namespace

DominatorTree::DominatorTree(Function& func) : func_(func) {}

void DominatorTree::Rebuild() {
  func_.RebuildCFG();
  doms_.clear();
  idom_.clear();
  children_.clear();
  frontier_.clear();

  std::vector<BasicBlock*> blocks;
  for (const auto& block : func_.GetBlocks()) {
    if (block) {
      blocks.push_back(block.get());
    }
  }
  if (blocks.empty()) {
    return;
  }

  auto* entry = func_.GetEntry();
  std::unordered_set<const BasicBlock*> all_blocks;
  for (auto* block : blocks) {
    all_blocks.insert(block);
  }

  for (auto* block : blocks) {
    if (block == entry) {
      doms_[block] = {block};
    } else {
      doms_[block] = all_blocks;
    }
  }

  bool changed = true;
  while (changed) {
    changed = false;
    for (auto* block : blocks) {
      if (block == entry) {
        continue;
      }

      const auto& preds = block->GetPredecessors();
      std::unordered_set<const BasicBlock*> new_doms;
      if (preds.empty()) {
        new_doms.insert(block);
      } else {
        new_doms = doms_.at(preds.front());
        for (size_t i = 1; i < preds.size(); ++i) {
          std::unordered_set<const BasicBlock*> intersect;
          const auto& pred_doms = doms_.at(preds[i]);
          for (const auto* candidate : new_doms) {
            if (pred_doms.count(candidate)) {
              intersect.insert(candidate);
            }
          }
          new_doms = std::move(intersect);
        }
        new_doms.insert(block);
      }

      if (new_doms != doms_.at(block)) {
        doms_[block] = std::move(new_doms);
        changed = true;
      }
    }
  }

  idom_[entry] = nullptr;
  for (auto* block : blocks) {
    if (block == entry) {
      continue;
    }
    BasicBlock* best = nullptr;
    for (const auto* candidate : doms_.at(block)) {
      if (candidate == block) {
        continue;
      }
      bool is_immediate = true;
      for (const auto* other : doms_.at(block)) {
        if (other == block || other == candidate) {
          continue;
        }
        if (doms_.at(other).count(candidate) != 0U) {
          is_immediate = false;
          break;
        }
      }
      if (is_immediate) {
        best = const_cast<BasicBlock*>(candidate);
        break;
      }
    }
    idom_[block] = best;
    if (best) {
      children_[best].push_back(block);
    }
  }

  for (auto* block : blocks) {
    const auto& preds = block->GetPredecessors();
    if (preds.size() < 2) {
      continue;
    }
    auto* block_idom = GetIDom(block);
    for (auto* pred : preds) {
      auto* runner = pred;
      while (runner && runner != block_idom) {
        PushUnique(frontier_[runner], block);
        runner = GetIDom(runner);
      }
    }
  }
}

bool DominatorTree::Dominates(const BasicBlock* lhs, const BasicBlock* rhs) const {
  auto it = doms_.find(rhs);
  if (it == doms_.end()) {
    return false;
  }
  return it->second.count(lhs) != 0U;
}

BasicBlock* DominatorTree::GetIDom(const BasicBlock* bb) const {
  auto it = idom_.find(bb);
  return it == idom_.end() ? nullptr : it->second;
}

const std::vector<BasicBlock*>& DominatorTree::GetChildren(const BasicBlock* bb) const {
  static const std::vector<BasicBlock*> empty;
  auto it = children_.find(bb);
  return it == children_.end() ? empty : it->second;
}

const std::vector<BasicBlock*>& DominatorTree::GetDominanceFrontier(
    const BasicBlock* bb) const {
  static const std::vector<BasicBlock*> empty;
  auto it = frontier_.find(bb);
  return it == frontier_.end() ? empty : it->second;
}

}  // namespace ir
