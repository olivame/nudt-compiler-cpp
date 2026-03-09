#include <exception>
#include <iostream>

#include "frontend/AntlrDriver.h"
#include "ir/IR.h"
#include "irgen/IRGen.h"
#include "mir/MIR.h"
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
      std::cout << antlr.tree->toStringTree(antlr.parser.get()) << "\n";
      need_blank_line = true;
    }

    auto module = GenerateIR(antlr.tree);
    if (opts.emit_ir) {
      ir::IRPrinter printer;
      if (need_blank_line) {
        std::cout << "\n";
      }
      printer.Print(*module);
      need_blank_line = true;
    }

    if (opts.emit_asm) {
      auto machine_func = mir::LowerToMIR(*module);
      mir::RunRegAlloc(*machine_func);
      mir::RunFrameLowering(*machine_func);
      if (need_blank_line) {
        std::cout << "\n";
      }
      mir::PrintAsm(*machine_func, std::cout);
    }
  } catch (const std::exception& ex) {
    std::cerr << "error: " << ex.what() << "\n";
    return 1;
  }
  return 0;
}
