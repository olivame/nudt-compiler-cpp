# Lab1：语法树构建

## 1. 本实验定位

Lab1 负责从 SysY 源码得到 ANTLR 语法树，并提供可独立验证的语法树打印能力。当前仓库已经不再是只能解析 `simple_add.sy` 的最小文法，而是覆盖了后续 Lab 所需的主要 SysY 语法结构。

## 2. 当前实现范围

当前 `src/antlr4/SysY.g4` 支持：

- 基础类型：`int`、`float`、`void`
- 顶层结构：全局声明、函数定义
- 声明：`const`、普通变量、标量和数组、多变量声明
- 函数：返回类型、形参列表、数组形参
- 语句：赋值、表达式语句、空语句、块、`if/else`、`while`、`break`、`continue`、`return`
- 表达式：一元正负号、逻辑非、乘除模、加减、关系、相等、逻辑与、逻辑或
- 左值：普通变量与多维数组下标
- 字面量：十进制/八进制/十六进制整数，十进制/十六进制浮点数
- 注释与空白：行注释、块注释和空白跳过

## 3. 相关文件

- `src/antlr4/SysY.g4`
- `src/frontend/AntlrDriver.cpp`
- `src/frontend/SyntaxTreePrinter.cpp`
- `include/frontend/AntlrDriver.h`
- `include/frontend/SyntaxTreePrinter.h`
- `src/main.cpp`

## 4. 实现做法

`SysY.g4` 将词法规则和语法规则放在同一个 grammar 中。词法部分先定义关键字、运算符、分隔符、标识符、整数和浮点字面量；语法部分从 `compUnit` 开始，按 SysY 的层次拆成顶层项、声明、函数、块、语句和表达式。

表达式文法采用按优先级分层的方式组织：

```text
primaryExp -> unaryExp -> mulExp -> addExp -> relExp -> eqExp -> lAndExp -> lOrExp
```

这样可以让 ANTLR 直接保留表达式优先级和结合性，后续 Sema/IRGen 只需要按照对应节点递归访问即可。

前端驱动由 `ParseFileWithAntlr` 封装。它负责读取源文件、创建 ANTLR 输入流、lexer、token stream 和 parser，最后调用 `parser.compUnit()` 得到语法树根节点。语法树打印由 `PrintSyntaxTree` 完成，命令行通过 `--emit-parse-tree` 触发。

## 5. 构建与生成

首次构建前需要生成 ANTLR C++ 代码：

```bash
mkdir -p build/generated/antlr4
java -jar third_party/antlr-4.13.2-complete.jar \
  -Dlanguage=Cpp \
  -visitor -no-listener \
  -Xexact-output-dir \
  -o build/generated/antlr4 \
  src/antlr4/SysY.g4
```

只验证 Lab1 时建议使用 parse-only 构建：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCOMPILER_PARSE_ONLY=ON
cmake --build build -j "$(nproc)"
```

## 6. 验证方式

单用例：

```bash
./build/bin/compiler --emit-parse-tree test/test_case/functional/simple_add.sy
```

批量：

```bash
./scripts/test_lab1.sh test/test_case
```

脚本会把每个 `.sy` 的语法树输出写到日志目录，终端只保留测试进度和最终结果。
