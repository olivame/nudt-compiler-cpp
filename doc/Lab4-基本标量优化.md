# Lab4：基本标量优化

## 1. 本实验定位

Lab4 在 Lab2 的 IR 基础上实现基础标量优化，并通过 PassManager 形成可重复执行的优化流水线。当前优化默认启用，可通过 `--disable-ir-opt` 关闭，用于观察无优化基线。

## 2. 当前实现范围

当前已实现并接入的 IR 优化包括：

- `Mem2Reg`
- `ConstFold`
- `ConstProp`
- `CSE`
- `DCE`
- `CFGSimplify`
- `SimpleInline`
- `GEPSplit`
- `LocalMemOpt`

此外，默认 PassManager 中也会调用 Lab6 相关的 `LICM`，最终再运行 `ArrayReductionFold`。从实验边界看，Lab4 的重点是基础标量优化；Lab6 的重点是循环和性能专项优化。

## 3. 相关文件

- `include/ir/IR.h`
- `src/ir/analysis/DominatorTree.cpp`
- `src/ir/passes/PassManager.cpp`
- `src/ir/passes/Mem2Reg.cpp`
- `src/ir/passes/ConstFold.cpp`
- `src/ir/passes/ConstProp.cpp`
- `src/ir/passes/CSE.cpp`
- `src/ir/passes/DCE.cpp`
- `src/ir/passes/CFGSimplify.cpp`
- `src/ir/passes/SimpleInline.cpp`
- `src/ir/passes/GEPSplit.cpp`
- `src/ir/passes/LocalMemOpt.cpp`

## 4. PassManager 流程

`RunDefaultIRPasses(module, enable_ir_opt)` 会先重建 CFG。若优化关闭，则直接返回。若优化开启，则最多迭代 8 轮：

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

每轮结束后打印 IR 到字符串并与上一轮比较，若不再变化则提前停止。循环结束后再执行 `ArrayReductionFold` 并重建 CFG。

## 5. 主要优化说明

### 5.1 Mem2Reg

`Mem2Reg` 识别只被直接 `load/store` 访问的可提升 `alloca`，利用支配树和支配边界插入 PHI，并沿支配树重命名变量，将内存形式提升为 SSA 值。

当前可提升类型包括 `i32`、`float` 和 pointer。数组对象不会被直接提升。

### 5.2 常量折叠与传播

`ConstFold` 对常量二元运算、一元负号、比较、`zext` 和 `int/float` 转换做局部折叠。

`ConstProp` 基于已知常量映射迭代传播常量，支持 PHI 所有 incoming 相同时折叠为常量。

### 5.3 CFG 简化

`CFGSimplify` 支持：

- 常量条件分支改写为无条件跳转
- 删除不可达基本块
- 合并只有无条件跳转的中转块
- 折叠退化 PHI

### 5.4 CSE

`CSE` 当前是基本块内、保守的纯表达式公共子表达式消除。它会对交换律操作做 key 归一化，并可识别部分纯函数调用。

### 5.5 DCE

`DCE` 会删除无用算术、比较、转换、PHI、load、GEP 和 alloca，并对部分函数使用标记清扫方式删除无用 SSA 片段。对有调用或直接访问全局对象的函数会更保守。

### 5.6 SimpleInline / GEPSplit / LocalMemOpt

- `SimpleInline` 内联小型、直线、单返回值函数。
- `GEPSplit` 将复杂多下标 GEP 拆成多段 GEP，便于后续优化和 lowering。
- `LocalMemOpt` 在基本块内做 store-to-load forwarding、重复 load 消除和冗余 store 清理。

## 6. 验证方式

观察优化后 IR：

```bash
./build/bin/compiler --emit-ir test/test_case/functional/simple_add.sy
```

观察无优化 IR：

```bash
./build/bin/compiler --emit-ir --disable-ir-opt test/test_case/functional/simple_add.sy
```

单用例运行：

```bash
./scripts/verify_ir.sh test/test_case/functional/simple_add.sy test/test_result/ir --run
```

批量验证：

```bash
./scripts/test_lab4.sh
```

无优化基线：

```bash
./scripts/test_lab4_noopt.sh
```
