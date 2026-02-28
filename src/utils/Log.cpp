// 日志模块：
// - 统一输出调试信息、阶段信息与错误信息
// - 提供可配置的日志级别与输出位置（按需要实现）

#include "utils/Log.h"

#include <ostream>

void PrintHelp(std::ostream& os) {
  os << "SysY Compiler (课程实验最小可运行示例)\n"
     << "\n"
     << "用法:\n"
     << "  compiler [--help] [--ast-dot <file.dot>] <input.sy>\n"
     << "\n"
     << "选项:\n"
     << "  -h, --help        打印帮助信息并退出\n"
     << "  --ast-dot <path>  导出 AST Graphviz DOT 到指定文件\n"
     << "\n"
     << "说明:\n"
     << "  - 当前默认将 IR 输出到标准输出，可使用重定向写入文件:\n"
     << "      compiler test/test_case/simple_add.sy > out.ll\n";
}
