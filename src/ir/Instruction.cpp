#include "ir/IR.h"

namespace ir {

BinaryInst::BinaryInst(Opcode op, std::shared_ptr<Type> ty, Value* lhs,
                       Value* rhs, std::string name)
    : Instruction(op, std::move(ty), std::move(name)), lhs_(lhs), rhs_(rhs) {}

ReturnInst::ReturnInst(Value* val)
    : Instruction(Opcode::Ret, Type::Void(), ""), value_(val) {}

}  // namespace ir
