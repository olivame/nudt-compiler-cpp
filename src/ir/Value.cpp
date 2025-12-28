#include "ir/IR.h"

namespace ir {

ConstantInt::ConstantInt(int v) : Value(Type::Int32(), ""), value_(v) {
  set_name(std::to_string(v));
}

}  // namespace ir
