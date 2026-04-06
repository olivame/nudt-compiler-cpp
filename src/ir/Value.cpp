// SSA 值体系抽象：
// - 常量、参数、指令结果等统一为 Value
// - 提供类型信息与使用/被使用关系（按需要实现）
#include "ir/IR.h"

#include <algorithm>

namespace ir {

Value::Value(std::shared_ptr<Type> ty, std::string name)
    : type_(std::move(ty)), name_(std::move(name)) {}

const std::shared_ptr<Type>& Value::GetType() const { return type_; }

const std::string& Value::GetName() const { return name_; }

void Value::SetName(std::string n) { name_ = std::move(n); }

bool Value::IsVoid() const { return type_ && type_->IsVoid(); }

bool Value::IsInt1() const { return type_ && type_->IsInt1(); }

bool Value::IsInt32() const { return type_ && type_->IsInt32(); }

bool Value::IsPtrInt32() const { return type_ && type_->IsPtrInt32(); }

bool Value::IsFloat() const { return type_ && type_->IsFloat(); }

bool Value::IsPtrFloat() const { return type_ && type_->IsPtrFloat(); }

bool Value::IsConstant() const {
  return dynamic_cast<const ConstantValue*>(this) != nullptr;
}

bool Value::IsInstruction() const {
  return dynamic_cast<const Instruction*>(this) != nullptr;
}

bool Value::IsUser() const {
  return dynamic_cast<const User*>(this) != nullptr;
}

bool Value::IsFunction() const {
  return dynamic_cast<const Function*>(this) != nullptr;
}

void Value::AddUse(User* user, size_t operand_index) {
  if (!user) return;
  uses_.push_back(Use(this, user, operand_index));
}

void Value::RemoveUse(User* user, size_t operand_index) {
  uses_.erase(
      std::remove_if(uses_.begin(), uses_.end(),
                     [&](const Use& use) {
                       return use.GetUser() == user &&
                              use.GetOperandIndex() == operand_index;
                     }),
      uses_.end());
}

const std::vector<Use>& Value::GetUses() const { return uses_; }

void Value::ReplaceAllUsesWith(Value* new_value) {
  if (!new_value) {
    throw std::runtime_error("ReplaceAllUsesWith 缺少 new_value");
  }
  if (new_value == this) {
    return;
  }

  auto uses = uses_;
  for (const auto& use : uses) {
    auto* user = use.GetUser();
    if (!user) continue;
    size_t operand_index = use.GetOperandIndex();
    if (user->GetOperand(operand_index) == this) {
      user->SetOperand(operand_index, new_value);
    }
  }
}

User::User(std::shared_ptr<Type> ty, std::string name)
    : Value(std::move(ty), std::move(name)) {}

size_t User::GetNumOperands() const { return operands_.size(); }

Value* User::GetOperand(size_t index) const {
  if (index >= operands_.size()) {
    throw std::out_of_range("Operand index out of range");
  }
  return operands_[index];
}

void User::SetOperand(size_t index, Value* value) {
  if (index >= operands_.size()) {
    throw std::out_of_range("Operand index out of range");
  }
  if (operands_[index]) {
    operands_[index]->RemoveUse(this, index);
  }
  operands_[index] = value;
  if (value) {
    value->AddUse(this, index);
  }
}

void User::AddOperand(Value* value) {
  operands_.push_back(value);
  if (value) {
    value->AddUse(this, operands_.size() - 1);
  }
}

Argument::Argument(std::shared_ptr<Type> ty, std::string name, Function* parent, size_t arg_no)
    : Value(std::move(ty), std::move(name)), parent_(parent), arg_no_(arg_no) {}

Function* Argument::GetParent() const { return parent_; }

size_t Argument::GetArgNo() const { return arg_no_; }

ConstantValue::ConstantValue(std::shared_ptr<Type> ty, std::string name)
    : Value(std::move(ty), std::move(name)) {}

ConstantInt::ConstantInt(std::shared_ptr<Type> ty, int v)
    : ConstantValue(std::move(ty), ""), value_(v) {}

ConstantFloat::ConstantFloat(std::shared_ptr<Type> ty, float v)
    : ConstantValue(std::move(ty), ""), value_(v) {}

GlobalValue::GlobalValue(std::shared_ptr<Type> ty, std::string name)
    : User(std::move(ty), std::move(name)) {}

GlobalVariable::GlobalVariable(std::string name, std::shared_ptr<Type> type, ConstantValue* init)
    : GlobalValue(std::move(type), std::move(name)), init_(init) {}

Type::Type(Kind k) : kind_(k) {}

const std::shared_ptr<Type>& Type::GetVoidType() {
  static std::shared_ptr<Type> ty = std::make_shared<Type>(Kind::Void);
  return ty;
}

const std::shared_ptr<Type>& Type::GetInt1Type() {
  static std::shared_ptr<Type> ty = std::make_shared<Type>(Kind::Int1);
  return ty;
}

const std::shared_ptr<Type>& Type::GetInt32Type() {
  static std::shared_ptr<Type> ty = std::make_shared<Type>(Kind::Int32);
  return ty;
}

const std::shared_ptr<Type>& Type::GetPtrInt32Type() {
  static std::shared_ptr<Type> ty = std::make_shared<Type>(Kind::PtrInt32);
  return ty;
}

const std::shared_ptr<Type>& Type::GetFloatType() {
  static std::shared_ptr<Type> ty = std::make_shared<Type>(Kind::Float);
  return ty;
}

const std::shared_ptr<Type>& Type::GetPtrFloatType() {
  static std::shared_ptr<Type> ty = std::make_shared<Type>(Kind::PtrFloat);
  return ty;
}

Type::Kind Type::GetKind() const { return kind_; }

bool Type::IsVoid() const { return kind_ == Kind::Void; }

bool Type::IsInt1() const { return kind_ == Kind::Int1; }

bool Type::IsInt32() const { return kind_ == Kind::Int32; }

bool Type::IsPtrInt32() const { return kind_ == Kind::PtrInt32; }

bool Type::IsFloat() const { return kind_ == Kind::Float; }

bool Type::IsPtrFloat() const { return kind_ == Kind::PtrFloat; }

}  // namespace ir
