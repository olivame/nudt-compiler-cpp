# Lab5：寄存器分配与后端优化

## 1. 本实验定位

Lab5 将 Lab3 生成的虚拟寄存器 MIR 落地到真实 AArch64 物理寄存器，并完成 spill/reload、栈帧布局、callee-saved 保存恢复和后端局部优化。当前实现采用线性扫描寄存器分配。

## 2. 当前实现范围

当前 Lab5 已实现：

- 虚拟寄存器创建与寄存器类别记录
- live interval 构建
- GPR32 / GPR64 / FPR32 分类分配
- 跨调用活跃区间识别
- 线性扫描分配与 active 区间维护
- caller-saved / callee-saved 使用策略
- spill 栈槽创建和 load/store 重写
- PHI 边拷贝的特殊 spill 处理
- callee-saved 寄存器保存恢复
- 栈帧大小、栈槽 offset 和 16 字节对齐
- 多种机器级窥孔和循环相关后端优化

## 3. 相关文件

- `include/mir/MIR.h`
- `src/mir/RegAlloc.cpp`
- `src/mir/FrameLowering.cpp`
- `src/mir/AsmPrinter.cpp`
- `src/mir/passes/Peephole.cpp`
- `scripts/test_lab5.sh`

## 4. 寄存器分配做法

`RegAlloc.cpp` 的核心数据结构是：

- `Interval`：记录虚拟寄存器编号、寄存器类别、起止位置、是否跨调用、触达基本块。
- `Allocation`：记录该虚拟寄存器是否 spill、物理寄存器槽位或 spill 栈槽。

分配过程：

1. 遍历 MIR 指令，根据每条指令的 use/def 操作数建立 live interval。
2. 收集调用点位置，判断区间是否跨调用。
3. 扫描回边，保守延长循环中使用的区间，避免线性顺序低估循环活跃范围。
4. 将 interval 按 GPR/FPR 分组。
5. 对每组按起点排序，维护 active 集合。
6. 过期已结束区间并释放物理寄存器槽。
7. 若有可用槽则直接分配；否则选择 spill 当前区间或 spill active 中结束更晚的区间。
8. 根据分配结果重写 MIR 操作数，把虚拟寄存器替换成物理寄存器。
9. 对 spill 的 use 插入 `LoadStack`，对 spill 的 def 插入 `StoreStack`。

跨调用 GPR 区间会优先使用 `W19-W22` / `X19-X22` 对应槽位，避免被函数调用破坏。FPR 当前使用 `S8/S9/S11/S12` 等槽位。

## 5. 栈帧落地

`FrameLowering.cpp` 会：

- 扫描最终机器指令，收集实际使用的 callee-saved 寄存器。
- 为 callee-saved 保存位置创建栈槽。
- 为所有栈槽分配负向 FP offset。
- 将总栈帧大小按 16 字节对齐。
- 在入口块插入 `Prologue` 和 callee-saved store。
- 在每个 `Ret` 前插入 callee-saved load 和 `Epilogue`。

`AsmPrinter.cpp` 负责将这些伪指令展开为 AArch64 序言/尾声。

## 6. 后端窥孔与局部优化

`Peephole.cpp` 当前包含两类优化。

基础局部优化：

- 删除 `mov r, r` 和冗余 `PhiCopy`
- 合并 `mov imm` + `add` 为 `add #imm`
- 合并 `mul` + `add` 为 `madd`
- 将部分 `mov` 融入后续 ALU 指令
- 删除重复 `mov`
- 合并连续写同一栈槽的 store
- 对相邻 `store/load` 或重复 `load` 做转发
- 删除跳向顺序后继块的无条件分支
- 反转条件分支以去掉多余跳转

机器级循环/性能优化：

- PHI 边块的 load 转发
- 底测循环旋转
- 循环边界 load 外提
- 整数平方和循环向量化
- 浮点点积循环向量化
- 重复平方和循环折叠
- 饱和内层循环广播 store 折叠
- Game of Life 风格规则的机器级合并和 NEON 辅助序列

这些专项优化都通过模式匹配触发；若代码形态不满足安全条件，会保持原机器指令不变。

## 7. 验证方式

单用例：

```bash
./scripts/verify_asm.sh test/test_case/functional/simple_add.sy test/test_result/asm --run
```

批量：

```bash
./scripts/test_lab5.sh
```

只跑功能组：

```bash
./scripts/test_lab5.sh --skip-performance
```

`test_lab5.sh` 会统计生成汇编中的 copy、memory 和 stack 操作数量，便于观察后端优化效果。
