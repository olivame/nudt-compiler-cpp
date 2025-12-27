add_library(ir_analysis STATIC
  DominatorTree.cpp
  LoopInfo.cpp
)

target_link_libraries(ir_analysis PUBLIC
  build_options
  ir_core
)
