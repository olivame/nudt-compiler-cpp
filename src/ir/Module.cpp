// 保存函数列表并提供模块级上下文访问。

#include "ir/IR.h"

namespace ir {

Context& Module::GetContext() { return context_; }

const Context& Module::GetContext() const { return context_; }

Function* Module::CreateFunction(const std::string& name,
                                 std::shared_ptr<Type> ret_type) {
  functions_.push_back(std::make_unique<Function>(name, std::move(ret_type)));
  return functions_.back().get();
}

const std::vector<std::unique_ptr<Function>>& Module::GetFunctions() const {
  return functions_;
}

GlobalVariable* Module::CreateGlobalVariable(const std::string& name, std::shared_ptr<Type> type, ConstantValue* init) {
  global_variables_.push_back(std::make_unique<GlobalVariable>(name, std::move(type), init));
  return global_variables_.back().get();
}

const std::vector<std::unique_ptr<GlobalVariable>>& Module::GetGlobalVariables() const {
  return global_variables_;
}

}  // namespace ir
