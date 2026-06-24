# Lab3：指令选择与汇编生成

## 1. 本实验定位

Lab3 负责把 IR 翻译到面向 AArch64 的 MIR，再打印为汇编。当前后端已经不是早期的固定寄存器最小示例，而是使用 MIR 虚拟寄存器、栈槽、调用约定和后续寄存器分配协同完成汇编生成。

## 2. 当前实现范围

当前 Lab3 覆盖：

- IR `Module` / `Function` / `BasicBlock` 到 MIR 的结构映射
- 整数、浮点和指针寄存器类别区分
- 局部栈槽、全局变量、普通 load/store 和间接 load/store
- GEP 地址计算，包含数组元素大小、常量偏移、变下标和移位寻址
- 整数算术、浮点算术、取模、除法、幂二除法优化
- 整数/浮点比较、条件跳转和布尔值生成
- 函数调用、返回值和超过 8 个参数的栈传参
- PHI 节点 lowering 为边块 `PhiCopy`
- AArch64 汇编打印和 QEMU 运行验证

## 3. 相关文件

- `include/mir/MIR.h`
- `src/mir/MIRContext.cpp`
- `src/mir/MIRFunction.cpp`
- `src/mir/MIRBasicBlock.cpp`
- `src/mir/MIRInstr.cpp`
- `src/mir/Register.cpp`
- `src/mir/Lowering.cpp`
- `src/mir/AsmPrinter.cpp`
- `scripts/verify_asm.sh`
- `scripts/test_lab3_final.sh`

## 4. MIR 结构

MIR 层定义了：

- `MachineModule`
- `MachineFunction`
- `MachineBasicBlock`
- `MachineInstr`
- `Operand`
- `FrameSlot`
- `VRegInfo`

`Operand` 支持物理寄存器、虚拟寄存器、立即数、栈帧索引、标签、全局符号和条件码。`PhysReg` 中定义了 AArch64 常用的 `W/X/S` 寄存器、`SP`、`X29`、`X30` 和零寄存器。

## 5. Lowering 做法

`LowerToMIR` 遍历 IR 模块：

1. 先处理全局变量，记录符号名、大小和初始值。
2. 为每个有函数体的 IR 函数创建 `MachineFunction`。
3. 为 IR 基本块创建对应 MIR 基本块，并预先收集 PHI。
4. 将函数形参物化到栈槽。
5. 顺序 lowering 非 PHI 指令。
6. 为 PHI 生成边块和 `PhiCopy`。
7. 重排基本块，使线性扫描寄存器分配更容易处理边块和回边。

`Lowering.cpp` 使用 `ValueLoc` 记录 IR 值当前位于虚拟寄存器还是栈槽。常量、全局地址、局部地址和普通值通过 `MaterializeValue` / `MaterializeAddress` 统一物化。

## 6. 汇编打印

`AsmPrinter.cpp` 负责把 MIR 输出为 AArch64 汇编：

- 全局变量输出到 `.data`。
- 函数输出 `.global`、`.type`、函数标签和基本块局部标签。
- `Prologue` / `Epilogue` 展开为保存/恢复 `x29/x30` 和调整 `sp`。
- 栈访问会根据偏移选择 `sp` 或 `x29`，大偏移使用 `x16` 临时计算地址。
- 浮点立即数通过位模式移动到 GPR，再 `fmov` 到 FPR。
- 调用输出 `bl`，返回输出 `ret`。

## 7. 验证方式

全量构建：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCOMPILER_PARSE_ONLY=OFF
cmake --build build -j "$(nproc)"
```

单用例：

```bash
./scripts/verify_asm.sh test/test_case/functional/simple_add.sy test/test_result/asm --run
```

批量：

```bash
./scripts/test_lab3_final.sh
```

`test_lab3_final.sh` 覆盖当前仓库列出的 functional 与 performance 用例，内部调用 `verify_asm.sh` 完成汇编、链接、QEMU 执行和输出比对。
