# Lab1-6 实现方法详解

本文档从当前代码实现出发，详细说明 Lab1 到 Lab6 每个阶段的实现方法、关键数据结构、阶段边界和验证方式。它是对各单独 Lab 文档的展开版。

## 0. 总体架构

当前编译器主流程在 `src/main.cpp` 中串联：

```text
ParseFileWithAntlr
  -> PrintSyntaxTree 可选
  -> RunSema
  -> GenerateIR
  -> RunDefaultIRPasses
  -> IRPrinter 可选
  -> LowerToMIR
  -> RunRegAlloc
  -> RunPeephole
  -> RunFrameLowering
  -> PrintAsm
```

命令行由 `src/utils/CLI.cpp` 解析：

- `--emit-parse-tree` 输出语法树
- `--emit-ir` 输出 IR
- `--emit-asm` 输出 AArch64 汇编
- `--disable-ir-opt` 关闭默认 IR 优化
- `--help` 输出帮助

全量构建下默认输出 IR，并默认启用 IR 优化。parse-only 构建下只允许语法树输出。

## 1. Lab1：语法树构建

### 1.1 文法设计

ANTLR 文法位于 `src/antlr4/SysY.g4`。词法规则覆盖：

- 关键字：`const`、`int`、`float`、`void`、`if`、`else`、`while`、`break`、`continue`、`return`
- 运算符：算术、比较、逻辑、赋值
- 分隔符：括号、方括号、花括号、逗号、分号
- 标识符
- 十进制/八进制/十六进制整数
- 十进制/十六进制浮点
- 行注释、块注释、空白跳过

语法规则从 `compUnit` 开始。顶层项分为声明和函数定义：

```text
compUnit -> topLevelItem* EOF
topLevelItem -> decl | funcDef
```

声明继续拆为 `constDecl` 和 `varDecl`，函数定义包含返回类型、函数名、形参和函数体。语句覆盖赋值、表达式语句、空语句、块、条件、循环、跳转和返回。

表达式按照优先级分层：

```text
primaryExp
unaryExp
mulExp
addExp
relExp
eqExp
lAndExp
lOrExp
```

这种写法让 Sema 和 IRGen 能自然地按语法树层级递归处理优先级。

### 1.2 ANTLR 生成

ANTLR 生成文件不提交到仓库，生成到 `build/generated/antlr4/`：

```bash
mkdir -p build/generated/antlr4
java -jar third_party/antlr-4.13.2-complete.jar \
  -Dlanguage=Cpp \
  -visitor -no-listener \
  -Xexact-output-dir \
  -o build/generated/antlr4 \
  src/antlr4/SysY.g4
```

CMake 会把该目录加入 include path，供 `frontend`、`sem` 和 `irgen` 使用。

### 1.3 前端驱动

`ParseFileWithAntlr` 负责：

1. 打开 SysY 源文件。
2. 创建 ANTLR input stream。
3. 创建 lexer 和 token stream。
4. 创建 parser。
5. 调用 `compUnit()` 得到语法树根节点。

`SyntaxTreePrinter` 用 parser 的 rule name 信息递归打印语法树。Lab1 的输出只用于观察语法结构，不参与后续语义。

### 1.4 Lab1 验证

parse-only 构建：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCOMPILER_PARSE_ONLY=ON
cmake --build build -j "$(nproc)"
```

测试：

```bash
./scripts/test_lab1.sh test/test_case
```

## 2. Lab2：中间表示生成

Lab2 由三部分组成：Sema、IR 基础设施和 IRGen。

### 2.1 Sema 数据结构

核心类型在 `include/sem/Sema.h`：

- `SemanticType`：`Void`、`Int`、`Float`
- `ScalarConstant`：编译期标量常量，保存类型和值
- `ObjectBinding`：变量、常量或形参绑定
- `FunctionBinding`：函数签名绑定
- `SemanticContext`：记录对象使用和函数调用的解析结果

对象绑定中记录：

- 名称
- 类型
- 声明类别
- 是否数组形参
- 数组维度
- 对应语法树声明节点
- 是否有标量常量值

函数绑定中记录：

- 名称
- 返回类型
- 参数列表
- 函数定义节点
- 是否内建函数

### 2.2 符号表与作用域

`SymbolTable` 使用 `vector<unordered_map<string, ObjectBinding>>` 模拟作用域栈：

- `EnterScope()` 进入新作用域
- `ExitScope()` 离开作用域
- `Add()` 向当前作用域插入对象
- `Lookup()` 从内到外查找对象
- `ContainsInCurrentScope()` 检查同作用域重定义

全局作用域在构造时存在。函数参数和块内声明都会进入新的作用域。

### 2.3 Sema 三遍流程

`SemaVisitor::visitCompUnit` 采用三遍：

1. 第一遍处理所有全局声明。
2. 第二遍收集所有函数签名。
3. 第三遍检查函数体。

这样可以支持函数先调用后定义，同时能检测全局对象和函数重名、函数重定义、缺失或非法 `main` 等问题。

### 2.4 内建函数

`RegisterBuiltins` 注册 SysY 常见库函数：

- 输入：`getint`、`getch`、`getfloat`、`getarray`、`getfarray`
- 输出：`putint`、`putch`、`putfloat`、`putarray`、`putfarray`
- 计时：`starttime`、`stoptime`

数组参数用未知第一维 `-1` 表示。

### 2.5 语义检查

Sema 主要检查：

- 未声明标识符
- 重复定义
- 函数重定义
- 函数和全局对象重名
- 数组下标过多
- 数组下标必须是标量
- 数组维度必须是正整数常量
- 标量/数组初始化合法性
- 全局初始化必须是编译期常量
- 函数参数数量、类型和数组维度匹配
- `break/continue` 必须在循环中
- `return` 与函数返回类型匹配
- `void` 函数不能返回值
- 非 `void` 函数必须返回值
- `main` 必须是无参 `int main()`

表达式检查会计算表达式类型，并尽量记录编译期常量值。整数和浮点之间允许隐式转换，浮点不支持取模。

### 2.6 IR 类型和值体系

IR 基础设施在 `include/ir/IR.h`。类型包括：

- `Void`
- `Int1`
- `Int32`
- `PtrInt32`
- `Float`
- `PtrFloat`
- `Array`
- `Pointer`

值体系包括：

- `Value`
- `User`
- `Use`
- `Argument`
- `ConstantValue`
- `ConstantInt`
- `ConstantFloat`
- `ConstantArray`
- `ConstantZero`
- `GlobalValue`
- `GlobalVariable`
- `Instruction`

`User` 持有 operand 列表；`Value` 记录 uses。`SetOperand` 和 `AddOperand` 会维护轻量 use-def 关系，优化 pass 可以通过 uses 替换和删除指令。

### 2.7 IR 指令集合

当前 IR 指令包括：

- 算术：`Add`、`Sub`、`Mul`、`Div`、`Mod`、`Neg`
- 内存：`Alloca`、`Load`、`Store`
- 返回和分支：`Ret`、`Br`、`CondBr`
- 比较：`Cmp`、`FCmp`
- 转换：`Zext`、`SIToFP`、`FPToSI`
- 调用：`Call`
- 地址：`GEP`
- SSA 合流：`Phi`

`IRBuilder` 封装指令创建，`IRPrinter` 打印 LLVM 风格 IR。

### 2.8 IRGen 作用域管理

`IRGenImpl` 使用两个栈：

- `storage_map_stack_`：名称到存储位置或全局变量的映射
- `const_values_stack_`：名称到可折叠标量常量的映射

进入全局、函数或块时压栈，离开时弹栈。变量查找从栈顶向下查找，支持遮蔽外层变量。

### 2.9 函数生成

`visitFuncDef` 做法：

1. 解析返回类型。
2. 在 `Module` 中创建 `Function`。
3. 创建 `alloca` 块和 `entry` 块。
4. 进入函数作用域。
5. 为每个形参创建 `Argument`。
6. 在 `alloca` 块为形参创建槽位。
7. 在 `entry` 块把形参初值 store 到槽位。
8. 生成函数体。
9. 若末尾没有 terminator，则补隐式 return。
10. 让 `alloca` 块跳转到 `entry`。
11. 校验每个基本块都已终结。

### 2.10 声明和初始化

全局变量/常量：

- 标量生成 `GlobalVariable`，初始化为常量或 0。
- 数组初始化先展平，再构造 `ConstantArray` 或 `ConstantZero`。

局部变量/常量：

- 在函数入口块创建 `alloca`。
- 标量初始化生成 `store`。
- 数组初始化展平成元素序列，对每个元素生成 GEP 和 store。
- 未显式初始化的局部标量会初始化为 0。

数组初始化使用 `sub_sizes` 记录每一维子数组大小，缺省元素补零。

### 2.11 表达式生成

表达式生成递归访问 ANTLR 节点：

- 字面量生成 `ConstantInt` 或 `ConstantFloat`
- 左值查找绑定的存储位置
- 标量左值生成 `load`
- 数组下标生成 `GEP`
- 数组作为实参时衰变为首元素指针
- 常量标量直接返回常量值
- 整数和浮点混合运算插入 `SIToFP`
- 赋值或返回需要目标类型时插入 `SIToFP` 或 `FPToSI`
- `&&` / `||` 用基本块和临时栈槽保留短路语义

比较表达式生成 `Cmp` 或 `FCmp`，结果为 `i1`。需要作为整数值使用时可生成 `Zext`。

### 2.12 控制流生成

`if`：

1. 生成条件。
2. 创建 then、else 可选、merge 块。
3. 生成 `CondBr`。
4. then/else 未终结时跳到 merge。
5. 插入点移动到 merge。

`while`：

1. 创建 cond、body、exit 块。
2. 当前块跳到 cond。
3. cond 生成条件并分支到 body 或 exit。
4. body 生成循环体。
5. body 未终结时跳回 cond。
6. `break` 使用 exit，`continue` 使用 cond。

## 3. Lab3：指令选择与汇编生成

### 3.1 MIR 设计

MIR 层将 IR 进一步降低到接近 AArch64 的机器指令。核心类型：

- `MachineModule`
- `MachineFunction`
- `MachineBasicBlock`
- `MachineInstr`
- `Operand`
- `FrameSlot`
- `VRegInfo`

`Operand` 支持：

- `Reg`
- `VReg`
- `Imm`
- `FrameIndex`
- `Label`
- `Global`
- `Cond`

物理寄存器包含 GPR、FPR、FP/LR、SP 和零寄存器。虚拟寄存器带有 `RegClass`：

- `GPR32`
- `GPR64`
- `FPR32`

### 3.2 ValueLoc

Lowering 使用 `ValueLoc` 记录 IR 值位置：

- `FrameSlot`
- `VReg`

局部 alloca 通常映射到 frame index。短生命周期 SSA 值尽量保留在虚拟寄存器；跨块或需要保守处理的值会写回栈槽。

### 3.3 常量和地址物化

`MaterializeValue`：

- 整数常量生成 `MovImm`
- 浮点常量先以位模式放入 GPR，再 `MovRR` 到 FPR
- 全局变量生成 `LoadGlobal`
- frame slot 生成 `LoadStack`
- 已在虚拟寄存器中的值直接返回 VReg

`MaterializeAddress`：

- 全局变量生成全局地址
- alloca 的 frame slot 生成 `AddrStack`
- 指针值从栈槽 load 或直接使用 VReg

### 3.4 指令 Lowering

主要映射：

- `Alloca` -> 创建 frame slot
- `Store` -> `StoreStack` / `StoreGlobal` / `StoreR`
- `Load` -> `LoadStack` / `LoadGlobal` / `LoadR`
- `GEP` -> 地址累加，常量偏移用 immediate，幂二大小用 shift
- 整数 `Add/Sub/Mul/Div/Mod` -> `AddRR`、`SubRR`、`MulRR`、`SDivRR`、`MSubRRR`
- 浮点 `Add/Sub/Mul/Div` -> `FAdd`、`FSub`、`FMUL`、`FDiv`
- `SIToFP` -> `FCvtSI2FP`
- `FPToSI` -> `FCvtFP2SI`
- 比较 -> `CmpRR`/`FCmp` + `CSet`，或直接 flags 分支
- `Br` -> `B`
- `CondBr` -> `BCondFlag` 或 `BCond`
- `Call` -> 参数搬运、栈参数分配、`Call`、返回值搬运
- `Ret` -> 返回值搬运到 `W0/X0/S0`，再 `Ret`

### 3.5 调用约定

调用点分别统计 GPR 和 FPR 参数：

- 浮点参数优先使用 `S0-S7`
- 整数/指针参数优先使用 `W0-W7` 或 `X0-X7`
- 超出寄存器的参数放入调用点临时栈参数区
- 栈参数区按 16 字节对齐
- 调用结束后恢复 `sp`

被调用函数入口会把参数寄存器或栈上传入参数搬到本函数栈槽中。

### 3.6 PHI Lowering

IR PHI 在 MIR 中通过边块实现：

1. 为目标块中的 PHI 预先创建目标 VReg。
2. 对每个前驱边创建 `pred.to.target.phi` 边块。
3. 重定向原前驱到边块。
4. 在边块中物化 incoming 值。
5. 通过 `PhiCopy` 写到 PHI 目标。
6. 边块跳回目标块。

这样避免在目标块入口同时处理多个前驱的拷贝冲突。

### 3.7 汇编打印

`AsmPrinter` 输出：

- `.data` 全局变量
- `.text` 函数和基本块标签
- 序言：`stp x29, x30, [sp, #-16]!`、`mov x29, sp`、调整 `sp`
- 尾声：恢复 `sp`、`ldp x29, x30, [sp], #16`
- 栈访问：优先使用可编码偏移，大偏移用 `x16` 计算地址
- 全局访问：`adrp` + `add :lo12:` + `ldr/str`
- AArch64 整数、浮点、分支和调用指令

## 4. Lab4：基本标量优化

### 4.1 CFG 和支配分析

`Function::RebuildCFG` 根据 terminator 重建前驱/后继。`DominatorTree` 计算支配关系、直接支配、支配树子节点和支配边界，为 Mem2Reg 和循环分析提供基础。

### 4.2 PassManager

默认优化流程最多迭代 8 轮，每轮执行：

```text
Mem2Reg
ConstFold
CFGSimplify
SimpleInline
GEPSplit
ConstProp
ConstFold
CSE
LICM
LocalMemOpt
CSE
DCE
CFGSimplify
ConstFold
```

每轮后打印模块文本并比较是否变化，不变化则停止。最后执行 `ArrayReductionFold`。

### 4.3 Mem2Reg

Mem2Reg 的步骤：

1. 收集可提升 alloca。
2. 找出 store 所在定义块。
3. 基于支配边界插入 PHI。
4. 沿支配树重命名。
5. load 替换为当前 SSA 值。
6. store 更新当前 SSA 栈。
7. 为后继块的 PHI 添加 incoming。

可提升对象必须只通过直接 load/store 访问，类型为 `i32`、`float` 或 pointer。

### 4.4 常量优化

`ConstFold` 做局部常量折叠；`ConstProp` 做基于 known map 的迭代传播。两者都覆盖整数、浮点、比较、转换和部分 PHI。

### 4.5 CFGSimplify

CFG 简化包括：

- 常量条件分支改无条件分支
- 删除不可达块
- 合并只有无条件跳转的中间块
- 移除退化 PHI

删除块时会同步清理后继 PHI incoming。

### 4.6 CSE

CSE 在基本块内维护表达式 key。支持：

- 二元表达式
- 一元表达式
- 整数/浮点比较
- 转换
- GEP
- 可证明纯的 call

加法、乘法、相等和不等比较会做交换律归一化。

### 4.7 DCE

DCE 分两层：

- 删除明显无用且无副作用的指令。
- 对部分函数执行 mark-sweep，从 store、ret、branch、call 等 live root 反向标记依赖，删除未标记的可清扫指令。

对有调用或直接访问全局的函数更保守。

### 4.8 其他基础优化

- `SimpleInline` 内联小型直线函数。
- `GEPSplit` 拆分复杂 GEP。
- `LocalMemOpt` 做基本块内 store-load forwarding、重复 load 消除和无用 store 清理。

## 5. Lab5：寄存器分配与后端优化

### 5.1 Live interval 构建

`RegAlloc.cpp` 为每个 VReg 建立 interval：

- `start`
- `end`
- `reg_class`
- `crosses_call`
- `touched_blocks`

通过机器指令 opcode 查询 use/def operand index。PHI 边块会把 PHI 目标位置纳入 interval。调用位置会让跨调用 interval 标记 `crosses_call`。

对循环回边，线性顺序可能低估活跃范围；实现会扫描向前跳转，把循环中使用的外部定义值延长到 loop end。

### 5.2 线性扫描分配

分配步骤：

1. 将 GPR 和 FPR interval 分组。
2. 按 start 排序。
3. 维护 active 列表。
4. 新 interval 开始时过期已结束区间。
5. 在允许槽位里找空闲寄存器。
6. 没有空闲槽时，根据结束位置 spill 当前或 spill active 中结束更晚的区间。

寄存器槽策略：

- 普通 GPR 可使用 caller-saved 和 callee-saved 槽。
- 跨调用 GPR 优先使用 callee-saved 槽。
- FPR 使用固定的 FPR 槽集合。

### 5.3 Spill 重写

spill 的 use：

- 选择不与当前指令寄存器冲突的 scratch。
- 在当前指令前插入 `LoadStack scratch, spill_slot`。
- 将 use 操作数替换成 scratch。

spill 的 def：

- 将 def 操作数替换为 scratch。
- 在当前指令后插入 `StoreStack scratch, spill_slot`。

`PhiCopy` 有特殊处理，避免目标被 spill 时形成错误的并行拷贝。

### 5.4 FrameLowering

FrameLowering 做：

1. 扫描使用到的 callee-saved 寄存器。
2. 为每个 callee-saved 寄存器创建栈槽。
3. 为所有 frame slot 分配负向 offset。
4. 计算 16 字节对齐后的 frame size。
5. 在入口插入 `Prologue` 和保存 callee-saved。
6. 在每个返回前恢复 callee-saved，并插入 `Epilogue`。

### 5.5 Peephole

基础 peephole 包括：

- 自拷贝删除
- 立即数 add 合并
- `mul + add` 合并为 `madd`
- mov 融入 ALU
- 重复 mov 删除
- 同栈槽连续 store 合并
- store-load forwarding
- 重复 load 消除
- 分支落空优化和条件反转

循环/性能 peephole 包括：

- PHI 边加载转发
- 底测循环旋转
- 循环边界 load 外提
- 平方和向量化
- 浮点点积向量化
- 重复平方和折叠
- 饱和内层循环广播填充
- Game of Life 规则合并

## 6. Lab6：并行与循环优化

### 6.1 LoopInfo

LoopInfo 基于支配树识别回边。若 `succ` 支配当前 `latch`，则 `latch -> succ` 是回边。随后从 latch 反向收集自然循环块。

LoopInfo 还会：

- 选择唯一外部前驱作为 preheader。
- 收集所有退出块。
- 按循环块数量排序，先处理较内层循环。

### 6.2 LICM

LICM 对循环内指令做安全外提。候选指令必须：

- 没有不可忽略副作用。
- 操作数不在循环内定义。
- 循环有 preheader。
- 除法/取模必须能证明安全。
- call 必须能证明是纯函数。
- load 必须来自稳定对象，并且循环内不会 clobber。

外提时把指令移动到 preheader terminator 之前。

### 6.3 数组归约折叠

`ArrayReductionFold` 匹配数组求和取模结构：

```text
sum = 0
for i in [0, N):
  sum += a[i]
result = sum % M
```

若数组元素在循环前可证明为已知常量，就计算单轮增量。若外层循环只是重复执行该模式并取模，则利用周期：

```text
period = modulus / gcd(increment, modulus)
result = (repeat_count % period * increment) % modulus
```

在安全时直接重写函数 CFG。

### 6.4 重复纯调用循环缩减

另一个 IR 级优化匹配：

- 外层循环重复执行。
- 内层循环满足饱和结构。
- 循环中唯一浮点 call 是纯读函数。
- 循环内没有影响外部语义的 store/call。

匹配后将外层迭代压缩，并在出口处把累加值乘以重复次数。

### 6.5 机器级 NEON 向量化

后端 peephole 中定义了多个伪指令：

- `VecZero4S`
- `VecSquareAcc128`
- `VecReduce4S`
- `VecDotAcc128`
- `VecReduceF32`
- `VecFillF32Range`
- `VecLifeStep4`

这些伪指令由 `AsmPrinter` 展开为 NEON 指令序列。

触发模式：

- 平方和循环：一次处理 128 个 `i32` 元素，使用多个向量累加器，最后横向归约。
- 浮点点积循环：一次处理 128 个 `float` 元素，使用 `fmla` 累加。
- 浮点区间填充：将重复 store 改成向量批量 store 加尾部标量 store。
- 生命游戏规则：合并复杂条件分支和多行邻域 load，使用 NEON 并行计算局部规则。

所有模式都要求严格的指令形态、块布局、寄存器占用和副作用条件。若不满足就不改写。

## 7. 验证总表

| 阶段 | 推荐命令 |
| --- | --- |
| Lab1 | `./scripts/test_lab1.sh test/test_case` |
| Lab2 | `./scripts/test_lab2_full.sh` |
| Lab3 | `./scripts/test_lab3_final.sh` |
| Lab4 | `./scripts/test_lab4.sh` |
| Lab4 无优化基线 | `./scripts/test_lab4_noopt.sh` |
| Lab5 | `./scripts/test_lab5.sh` |
| Lab6 | `./scripts/test_lab4.sh` + `./scripts/test_lab5.sh` + 性能样例对比 |

单用例 IR：

```bash
./scripts/verify_ir.sh test/test_case/functional/simple_add.sy test/test_result/ir --run
```

单用例 AArch64：

```bash
./scripts/verify_asm.sh test/test_case/functional/simple_add.sy test/test_result/asm --run
```

## 8. 当前实现边界

- 当前 IR 和 MIR 框架是课程实验实现，不是完整 LLVM 子集。
- Lab6 未实现线程级并行运行时，主要是循环优化、SIMD 和专项折叠。
- 部分后端向量化依赖严格模式匹配，形态不匹配时会自动回退到普通代码。
- 修改 grammar 后必须同步更新 Sema 和 IRGen visitor。
- 新增 IR 指令后必须同步更新 IRPrinter、优化 pass、MIR lowering 和 AsmPrinter。
