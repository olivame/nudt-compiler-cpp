// 常量传播（Constant Propagation）：
// - 沿 use-def 关系传播已知常量
// - 将可替换的 SSA 值改写为常量，暴露更多折叠机会
// - 常与 ConstFold、DCE、CFGSimplify 迭代配合使用

