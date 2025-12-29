// SSA 值体系抽象：
// - 常量、参数、指令结果等统一为 Value
// - 提供类型信息与使用/被使用关系（按需要实现）
#include "ir/IR.h"

namespace ir {

ConstantInt::ConstantInt(int v) : Value(Type::Int32(), ""), value_(v) {
  set_name(std::to_string(v));
}

}  // namespace ir
