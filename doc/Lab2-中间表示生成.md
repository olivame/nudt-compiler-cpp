# Lab2：中间表示生成

## 1. 本实验定位

Lab2 负责完成“语法树 -> 语义检查 -> LLVM 风格 IR”的前中端主链路。当前仓库已经实现 Sema 和 IRGen 的主要 SysY 覆盖，不再停留在早期的“局部 `int` 变量 + 加法 + return”最小示例。

## 2. 当前实现范围

当前 Lab2 覆盖：

- 多层作用域与符号表
- 全局变量、全局常量、局部变量、局部常量和函数形参
- 标量和数组声明、数组维度检查、数组初始化展开
- `int` / `float` 类型检查和隐式转换
- 函数签名预收集、函数重定义检查、函数调用参数检查
- SysY 常见内建函数声明：`getint`、`getch`、`getfloat`、`getarray`、`getfarray`、`putint`、`putch`、`putfloat`、`putarray`、`putfarray`、`starttime`、`stoptime`
- `if/else`、`while`、`break`、`continue`、`return`
- 算术、比较、逻辑表达式和短路求值
- LLVM 风格 IR 打印和 `verify_ir.sh` 运行验证

## 3. 相关文件

语义分析：

- `include/sem/Sema.h`
- `include/sem/SymbolTable.h`
- `src/sem/Sema.cpp`
- `src/sem/SymbolTable.cpp`
- `src/sem/ConstEval.cpp`

IR 基础设施：

- `include/ir/IR.h`
- `src/ir/Type.cpp`
- `src/ir/Value.cpp`
- `src/ir/Instruction.cpp`
- `src/ir/BasicBlock.cpp`
- `src/ir/Function.cpp`
- `src/ir/Module.cpp`
- `src/ir/IRBuilder.cpp`
- `src/ir/IRPrinter.cpp`

IR 生成：

- `include/irgen/IRGen.h`
- `src/irgen/IRGenDriver.cpp`
- `src/irgen/IRGenFunc.cpp`
- `src/irgen/IRGenDecl.cpp`
- `src/irgen/IRGenStmt.cpp`
- `src/irgen/IRGenExp.cpp`

## 4. Sema 实现说明

`RunSema` 使用 `SemaVisitor` 直接访问 ANTLR 语法树。整体采用三遍策略：

1. 第一遍处理所有全局声明，让全局对象先进入符号表。
2. 第二遍收集函数签名，支持函数间相互调用。
3. 第三遍检查函数体，并绑定变量使用和函数调用。

符号表由 `SymbolTable` 维护，内部使用作用域栈。进入函数或块时压入新作用域，离开时弹出。`SemanticContext` 保存两类绑定结果：

- `LValContext* -> ObjectBinding`
- `UnaryExpContext* -> FunctionBinding`

IRGen 会复用这些绑定结果，避免重复实现名字查找。

Sema 中还会完成常量表达式求值、数组维度合法性检查、初始化常量性检查、函数返回类型检查、`break/continue` 所在循环深度检查和函数参数类型/维度检查。

## 5. IR 基础设施说明

当前 IR 包含：

- 类型：`void`、`i1`、`i32`、`float`、`i32*`、`float*`、通用 pointer、array
- 常量：`ConstantInt`、`ConstantFloat`、`ConstantArray`、`ConstantZero`
- 值体系：`Value`、`User`、`Use`、`Argument`、`GlobalVariable`
- 指令：`Add/Sub/Mul/Div/Mod/Neg`、`Alloca`、`Load`、`Store`、`Ret`、`Cmp`、`FCmp`、`Zext`、`Br`、`CondBr`、`Call`、`GEP`、`SIToFP`、`FPToSI`、`Phi`
- 组织结构：`BasicBlock`、`Function`、`Module`

`IRBuilder` 封装指令创建和插入点管理；`IRPrinter` 将 IR 打印成 `.ll` 风格文本，供调试、LLVM 工具链和测试脚本使用。

## 6. IRGen 实现说明

IRGen 入口是 `GenerateIR(comp_unit, sema)`。它创建 `Module`，构造 `IRGenImpl`，再从语法树根节点开始访问。

核心做法：

- 使用 `storage_map_stack_` 记录每层作用域中的变量到存储位置的映射。
- 使用 `const_values_stack_` 记录可直接折叠的标量常量。
- 全局变量/常量生成 `GlobalVariable`。
- 局部变量/常量在函数入口分配 `alloca`，再通过 `store/load` 使用。
- 数组初始化先按维度展开为扁平序列，缺省位置补零，再用 GEP 逐元素写入。
- 函数形参先创建 `Argument`，再存入入口栈槽，函数体内按普通变量访问。
- 数组形参以 pointer 形式表示，访问时会根据是否为参数决定是否需要额外 leading zero。
- 表达式递归生成 IR，必要时插入 `SIToFP` 或 `FPToSI`。
- `&&` 和 `||` 使用控制流块和临时栈槽实现短路语义。
- `if/while` 生成条件块、then/body/exit/merge 块，并保证基本块被 terminator 正确终结。
- `break` 跳到当前循环 exit，`continue` 跳到当前循环 cond。

## 7. 构建与验证

全量构建：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCOMPILER_PARSE_ONLY=OFF
cmake --build build -j "$(nproc)"
```

单用例生成 IR：

```bash
./build/bin/compiler --emit-ir test/test_case/functional/simple_add.sy
```

单用例运行 IR：

```bash
./scripts/verify_ir.sh test/test_case/functional/simple_add.sy test/test_result/ir --run
```

批量验证：

```bash
./scripts/test_lab2_full.sh
```

如果需要观察优化前 IR，可使用：

```bash
./build/bin/compiler --emit-ir --disable-ir-opt test/test_case/functional/simple_add.sy
```
