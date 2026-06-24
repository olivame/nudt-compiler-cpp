# Lab3：指令选择与汇编生成进度归档

本文档记录 Lab3 当前后端实现状态。早期“固定寄存器 + 全栈槽”的描述已经过期；当前后端已接入虚拟寄存器 MIR、AArch64 lowering、调用约定、PHI 边拷贝、寄存器分配前的机器表示和完整汇编验证脚本。

## 1. 当前状态

Lab3 当前已完成当前仓库实验范围内的 IR 到 AArch64 汇编主链路：

```text
IR
  -> LowerToMIR
  -> MachineModule / MachineFunction / MachineBasicBlock
  -> 虚拟寄存器 MIR
  -> 后续 RegAlloc / Peephole / FrameLowering
  -> PrintAsm
```

Lab3 阶段关注的是指令选择与汇编生成；Lab5 在此基础上完成真实物理寄存器分配和后端优化。

## 2. 核心实现点

- MIR 支持虚拟寄存器、物理寄存器、立即数、栈槽、标签和全局符号。
- 整数算术 lowering 到 `AddRR`、`SubRR`、`MulRR`、`SDivRR`、`MSubRRR` 等机器指令。
- 取模通过 `sdiv` + `msub` 实现。
- 幂二除法/取模有专门 lowering，使用符号修正和算术右移。
- 浮点算术 lowering 到 `FAdd`、`FSub`、`FMUL`、`FDiv`、`FNeg`。
- 类型转换 lowering 到 `FCvtSI2FP` 和 `FCvtFP2SI`。
- 比较表达式在只服务本地条件分支时直接生成 flags 分支，否则生成 `cmp/fcmp + cset`。
- GEP 根据数组元素大小生成常量偏移、`add` 移位寻址或乘法缩放。
- 全局变量使用 `adrp + add + ldr/str` 访问。
- 函数调用按 AArch64 ABI 分配 `W/X0-W/X7` 和 `S0-S7` 参数寄存器，超出部分走栈参数区。
- 返回值从 `W0` / `X0` / `S0` 搬到虚拟寄存器或由返回指令搬回。
- PHI 通过前驱边块和 `PhiCopy` lowering，保证进入目标块前完成拷贝。

## 3. 当前验证入口

单用例：

```bash
./scripts/verify_asm.sh test/test_case/functional/simple_add.sy test/test_result/asm --run
```

Lab3 批量：

```bash
./scripts/test_lab3_final.sh
```

脚本会覆盖当前 functional 和 performance 用例集合，生成汇编、链接 AArch64 可执行文件、在 QEMU 下运行，并与同名 `.out` 比对。

## 4. 与 Lab5/Lab6 的关系

- Lab3 负责从 IR 生成语义正确的虚拟寄存器 MIR 和可打印汇编基础。
- Lab5 负责把虚拟寄存器分配到物理寄存器，并处理 spill、栈帧和后端窥孔。
- Lab6 在 IR 和 MIR 两层加入循环/向量化专项优化。

因此如果调试最终汇编，应先确认：

1. IR 是否正确。
2. Lowering 产生的 MIR 是否表达了正确语义。
3. RegAlloc 后是否还有虚拟寄存器残留。
4. FrameLowering 后栈槽和 callee-saved 是否正确。
5. AsmPrinter 输出是否符合 AArch64 汇编约束。
