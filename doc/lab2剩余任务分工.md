# Lab2 任务分工完成归档

本文档原用于记录 Lab2 剩余任务分工。当前 Lab2 已完成当前仓库实验范围内的 Sema 与 IRGen 主链路，因此本文档改为完成情况归档。

## 1. 原始任务与当前状态

### 1.1 基础表达式与赋值支持

状态：已完成。

覆盖内容：

- 二元运算：`+`、`-`、`*`、`/`、`%`
- 一元运算：`+x`、`-x`
- 赋值语句
- 逗号分隔多变量声明
- 基础常量折叠
- `int` / `float` 隐式转换

相关文件：

- `src/irgen/IRGenExp.cpp`
- `src/irgen/IRGenStmt.cpp`
- `src/irgen/IRGenDecl.cpp`
- `src/ir/IRBuilder.cpp`
- `src/ir/Instruction.cpp`
- `src/ir/IRPrinter.cpp`

### 1.2 控制流支持

状态：已完成。

覆盖内容：

- `if/else`
- `while`
- `break`
- `continue`
- 比较表达式
- 逻辑非
- `&&` / `||` 短路求值
- 基本块终结状态维护

相关文件：

- `src/irgen/IRGenStmt.cpp`
- `src/irgen/IRGenExp.cpp`
- `include/irgen/IRGen.h`

### 1.3 函数、全局变量、数组与常量支持

状态：已完成。

覆盖内容：

- 全局变量和全局常量
- 局部变量和局部常量
- 函数定义与返回类型
- 函数形参和实参
- 函数调用
- 内建库函数声明
- 标量和数组常量
- 多维数组初始化展开
- 数组下标访问与 GEP
- 数组形参衰变为指针

相关文件：

- `src/sem/Sema.cpp`
- `src/sem/SymbolTable.cpp`
- `src/irgen/IRGenFunc.cpp`
- `src/irgen/IRGenDecl.cpp`
- `src/irgen/IRGenExp.cpp`
- `include/ir/IR.h`

## 2. 当前 Lab2 主流程

Lab2 当前流程为：

```text
ANTLR 语法树
  -> RunSema
  -> SemanticContext 名称绑定
  -> GenerateIR
  -> IRPrinter / verify_ir.sh
```

`Sema` 采用三遍：

1. 处理全局声明。
2. 收集函数签名。
3. 检查函数体。

`IRGen` 直接消费 `SemanticContext` 中的对象和函数绑定，使用作用域栈记录变量存储位置和可折叠常量。

## 3. 当前验证入口

基础 IR 生成回归：

```bash
./scripts/test_lab2_ir1.sh
```

全量 IR 语义验证：

```bash
./scripts/test_lab2_full.sh
```

单用例：

```bash
./scripts/verify_ir.sh test/test_case/functional/simple_add.sy test/test_result/ir --run
```

## 4. 后续维护建议

- 修改 `SysY.g4` 后，需要同步检查 `src/sem` 与 `src/irgen` 中对应 visitor。
- 新增 IR 指令后，需要同时更新 `IRBuilder`、`Instruction`、`IRPrinter`、优化 pass 和 MIR lowering。
- 新增语义规则时，应优先在 `Sema` 里绑定和验证，再让 IRGen 假定输入已合法。
