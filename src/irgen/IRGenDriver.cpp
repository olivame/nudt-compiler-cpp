// IR 生成驱动（Driver）：
// - 驱动 Visitor 遍历 AST，调度各子模块完成翻译
// - 统一管理模块级翻译入口与上下文（Module/IRBuilder 等）
// - 组织函数/语句/表达式/声明等翻译流程
