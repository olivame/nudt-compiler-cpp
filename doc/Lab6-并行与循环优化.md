# Lab6：并行与循环优化

## 1. 本实验定位

Lab6 在基础标量优化和后端可运行链路之上，围绕循环识别、循环不变代码外提、循环归约折叠、机器级向量化和性能专项优化继续提升生成代码质量。

当前实现中的“并行”主要体现为 SIMD/NEON 向量化和循环结构折叠；仓库没有引入线程级运行时，也没有实现 OpenMP 式多线程并行。

## 2. 当前实现范围

当前 Lab6 已实现：

- 自然循环识别
- loop header / latch / preheader / exits 收集
- 基于 `LoopInfo` 的 LICM
- 可安全投机的纯函数识别
- 部分 load 外提
- 数组求和取模循环折叠
- 重复纯调用累加循环缩减
- 整数平方和循环 NEON 向量化
- 浮点点积循环 NEON 向量化
- 浮点区间填充向量化
- Game of Life 风格邻域规则的机器级模式优化

## 3. 相关文件

- `src/ir/analysis/DominatorTree.cpp`
- `src/ir/analysis/LoopInfo.cpp`
- `src/ir/passes/LICM.cpp`
- `src/ir/passes/ArrayReductionFold.cpp`
- `src/ir/passes/PassManager.cpp`
- `src/mir/passes/Peephole.cpp`
- `src/mir/AsmPrinter.cpp`

## 4. 循环分析

`LoopInfo::Rebuild` 先重建 CFG，再构建支配树。若一条边 `latch -> header` 满足 `header` 支配 `latch`，则认为它是回边，并据此反向收集自然循环块。

每个 `Loop` 记录：

- `header`
- `latch`
- `preheader`
- `blocks`
- `exits`

`preheader` 只在循环头有唯一外部前驱，且该前驱以无条件跳转进入 header 时选中。LICM 等优化会依赖这个条件。

## 5. LICM

`LICM.cpp` 会在循环中寻找可外提指令。当前候选包括：

- 算术和比较指令
- 类型转换
- 部分 GEP
- 安全的整数除法/取模
- 可证明纯且可投机的函数调用
- 小循环中不会被 clobber 的稳定内存对象 load

外提条件包括：

- 所有操作数都不在循环内定义。
- 循环有合法 preheader。
- 指令本身没有不可忽略副作用。
- 对 load 来说，循环内不能有可能改写同一内存对象的 store 或不纯 call。

满足条件后，指令会被移动到 preheader 的 terminator 之前。

## 6. ArrayReductionFold

`ArrayReductionFold.cpp` 实现了两个 IR 级专项优化。

第一类是数组求和取模折叠：

- 匹配 `i` 从 0 到常量边界的求和循环。
- 识别数组元素 load、累加 PHI 和循环出口处的 `% modulus`。
- 如果数组值在循环前可由支配关系证明为已知常量，则求出单次循环增量。
- 若外层循环只是重复执行该求和并取模，则将整个函数重写为闭式计算。

第二类是重复纯调用累加缩减：

- 匹配外层重复循环和饱和内层循环。
- 确认循环内只有本地 store 和唯一纯浮点 call。
- 将外层循环次数压缩，并在循环出口插入按重复次数缩放的浮点乘法。

这些优化都非常保守，只有在结构、边界、支配关系、副作用条件全部满足时才触发。

## 7. 后端机器级向量化

`Peephole.cpp` 中包含多种机器级循环模式识别。匹配成功后会插入专门的 MIR 伪指令，再由 `AsmPrinter.cpp` 展开为 NEON 指令序列。

主要模式：

- `VectorizeSquareSumLoops`：识别整数平方和循环，生成 `VecZero4S`、`VecSquareAcc128`、`VecReduce4S`。
- `VectorizeFloatDotLoops`：识别浮点点积循环，生成 `VecDotAcc128` 和 `VecReduceF32`。
- `CollapseSaturatedInnerBroadcastStores`：将部分饱和内层循环的重复 store 改写为 `VecFillF32Range`。
- `FoldLifeRuleStoreDiamonds`：识别 Game of Life 风格规则判断和 store 菱形结构，压缩条件链，并可插入 `VecLifeStep4`。
- `CollapseRepeatedSquareSumLoop`：对重复平方和外层循环做机器级折叠。

后端向量化会检查寄存器占用、调用、副作用、块顺序、栈槽、循环边界和具体指令形态。若任一条件不满足，就不会改写。

## 8. 验证方式

Lab6 没有单独脚本，建议使用 Lab4/Lab5 的全链路测试覆盖功能正确性：

```bash
./scripts/test_lab4.sh
./scripts/test_lab5.sh
```

观察优化收益可使用：

```bash
./build/bin/compiler --emit-ir test/test_case/performance/vector_mul3.sy
./build/bin/compiler --emit-ir --disable-ir-opt test/test_case/performance/vector_mul3.sy
./build/bin/compiler --emit-asm test/test_case/performance/vector_mul3.sy
```

也可以对比 `test_lab5.sh` 输出中的 copy/mem/stack 统计，以及 QEMU 运行耗时。
