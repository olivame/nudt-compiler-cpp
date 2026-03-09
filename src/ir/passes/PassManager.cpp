// IR Pass 管理：
// - 按优化级别组织优化 pipeline
// - 统一运行 pass、统计与调试输出（按需要扩展）
//
// Lab5 推荐顺序（可迭代多轮）：
// 1. ConstFold
// 2. CSE
// 3. DCE
// 4. CFGSimplify
