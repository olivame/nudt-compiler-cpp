// 简易命令行解析：仅支持输入文件路径。
#pragma once

#include <string>

struct CLIOptions {
  std::string input;
  bool show_help = false;
};

CLIOptions ParseCLI(int argc, char** argv);
