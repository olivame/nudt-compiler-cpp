// IR Module：
// - 保存全局变量与函数列表
// - 维护与目标相关的模块级信息（如需要）

#include "ir/IR.h"

namespace ir {

Context& Module::context() { return context_; }

const Context& Module::context() const { return context_; }

Function* Module::CreateFunction(const std::string& name,
                                 std::shared_ptr<Type> ret_type) {
  functions_.push_back(std::make_unique<Function>(name, std::move(ret_type)));
  return functions_.back().get();
}

const std::vector<std::unique_ptr<Function>>& Module::functions() const {
  return functions_;
}

}  // namespace ir
