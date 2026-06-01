#include <exception>
#include <iostream>
#include <stdexcept>

#include "frontend/AntlrDriver.h"
#include "frontend/SyntaxTreePrinter.h"
#if !COMPILER_PARSE_ONLY
#include "ir/IR.h"
#include "irgen/IRGen.h"
#include "mir/MIR.h"
#include "sem/Sema.h"
#endif
#include "utils/CLI.h"
#include "utils/Log.h"

int main(int argc, char** argv) {
  try {
    auto opts = ParseCLI(argc, argv);
    if (opts.show_help) {
      PrintHelp(std::cout);
      return 0;
    }

    auto antlr = ParseFileWithAntlr(opts.input);
    bool need_blank_line = false;
    if (opts.emit_parse_tree) {
      PrintSyntaxTree(antlr.tree, antlr.parser.get(), std::cout);
      need_blank_line = true;
    }

#if !COMPILER_PARSE_ONLY
    auto* comp_unit = dynamic_cast<SysYParser::CompUnitContext*>(antlr.tree);
    if (!comp_unit) {
      throw std::runtime_error(FormatError("main", "语法树根节点不是 compUnit"));
    }
    auto sema = RunSema(*comp_unit);

    auto module = GenerateIR(*comp_unit, sema);
    const bool enable_ir_opt = !opts.disable_ir_opt;
    ir::RunDefaultIRPasses(*module, enable_ir_opt);
    if (opts.emit_ir) {
      ir::IRPrinter printer;
      if (need_blank_line) {
        std::cout << "\n";
      }
      printer.Print(*module, std::cout);
      need_blank_line = true;
    }

    if (opts.emit_asm) {
      ir::RunLowerPhiToMemory(*module);
      auto machine_module = mir::LowerToMIR(*module);
      for (auto& func : machine_module->GetFunctions()) {
        mir::RunRegAlloc(*func);
        mir::RunFrameLowering(*func);
      }
      if (need_blank_line) {
        std::cout << "\n";
      }
      mir::PrintAsm(*machine_module, std::cout);
    }
#else
    if (opts.emit_ir || opts.emit_asm) {
      throw std::runtime_error(
          FormatError("main", "当前为 parse-only 构建；IR/汇编输出已禁用"));
    }
#endif
  } catch (const std::exception& ex) {
    PrintException(std::cerr, ex);
    return 1;
  }
  return 0;
}
