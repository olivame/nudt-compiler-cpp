#!/usr/bin/env bash
# Lab4 基本标量优化自动化测试脚本
# 复用框架提供的 verify_ir.sh / verify_asm.sh

set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
COMPILER="$PROJECT_ROOT/build/bin/compiler"
VERIFY_IR="$SCRIPT_DIR/verify_ir.sh"
VERIFY_ASM="$SCRIPT_DIR/verify_asm.sh"
RESULT_DIR="$PROJECT_ROOT/test/test_result/lab4_final"
RUN_PERFORMANCE=1
RUN_ASM=1

while [[ $# -gt 0 ]]; do
  case "$1" in
    --skip-performance)
      RUN_PERFORMANCE=0
      ;;
    --skip-asm)
      RUN_ASM=0
      ;;
    *)
      echo "用法: $0 [--skip-performance] [--skip-asm]" >&2
      exit 1
      ;;
  esac
  shift
done

RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m'

echo -e "${BLUE}=========================================================${NC}"
echo -e "${BLUE}           Lab4 基本标量优化自动化测试                   ${NC}"
echo -e "${BLUE}=========================================================${NC}"

if [[ ! -x "$COMPILER" ]]; then
  echo -e "${YELLOW}未找到编译器，正在尝试构建...${NC}"
  cmake -S "$PROJECT_ROOT" -B "$PROJECT_ROOT/build" -DCMAKE_BUILD_TYPE=Release > /dev/null
  cmake --build "$PROJECT_ROOT/build" -j "$(nproc)" > /dev/null
fi

mkdir -p "$RESULT_DIR"

QUICK_IR_CASES=(
  "test/test_case/functional/simple_add.sy"
  "test/test_case/functional/29_break.sy"
  "test/test_case/functional/95_float.sy"
)

FUNCTIONAL_CASES=(
  "test/test_case/functional/05_arr_defn4.sy"
  "test/test_case/functional/09_func_defn.sy"
  "test/test_case/functional/11_add2.sy"
  "test/test_case/functional/13_sub2.sy"
  "test/test_case/functional/15_graph_coloring.sy"
  "test/test_case/functional/22_matrix_multiply.sy"
  "test/test_case/functional/25_scope3.sy"
  "test/test_case/functional/29_break.sy"
  "test/test_case/functional/36_op_priority2.sy"
  "test/test_case/functional/95_float.sy"
  "test/test_case/functional/simple_add.sy"
)

PERFORMANCE_CASES=(
  "test/test_case/performance/01_mm2.sy"
  "test/test_case/performance/02_mv3.sy"
  "test/test_case/performance/03_sort1.sy"
  "test/test_case/performance/2025-MYO-20.sy"
  "test/test_case/performance/fft0.sy"
  "test/test_case/performance/gameoflife-oscillator.sy"
  "test/test_case/performance/if-combine3.sy"
  "test/test_case/performance/large_loop_array_2.sy"
  "test/test_case/performance/transpose0.sy"
  "test/test_case/performance/vector_mul3.sy"
)

passed=0
failed=0
failed_list=()
total_elapsed_ms=0

now_ms() {
  local ns
  ns=$(date +%s%N 2>/dev/null || true)
  if [[ "$ns" =~ ^[0-9]+$ ]]; then
    printf '%s\n' "$((ns / 1000000))"
  else
    printf '%s000\n' "$(date +%s)"
  fi
}

format_ms() {
  local ms=$1
  printf '%d.%03ds' "$((ms / 1000))" "$((ms % 1000))"
}

record_fail() {
  local tag=$1
  local name=$2
  ((failed++)) || true
  failed_list+=("[$tag] $name")
}

record_pass() {
  ((passed++)) || true
}

run_ir_case() {
  local sy_file=$1
  local tag=$2
  local full_path="$PROJECT_ROOT/$sy_file"
  local base
  base=$(basename "$sy_file")
  local case_dir="$RESULT_DIR/${tag,,}"
  local log_file="$case_dir/$base.log"
  local start_ms
  local end_ms
  local elapsed_ms

  mkdir -p "$case_dir"
  echo -n "[$tag] 测试 $base ... "
  start_ms=$(now_ms)
  if "$VERIFY_IR" "$full_path" "$case_dir" --run > "$log_file" 2>&1; then
    end_ms=$(now_ms)
    elapsed_ms=$((end_ms - start_ms))
    total_elapsed_ms=$((total_elapsed_ms + elapsed_ms))
    echo -e "${GREEN} 通过${NC} ($(format_ms "$elapsed_ms"))"
    record_pass
  else
    end_ms=$(now_ms)
    elapsed_ms=$((end_ms - start_ms))
    total_elapsed_ms=$((total_elapsed_ms + elapsed_ms))
    echo -e "${RED} 失败${NC} ($(format_ms "$elapsed_ms"))"
    record_fail "$tag" "$base"
  fi
}

run_asm_smoke() {
  local sy_file=$1
  local tag=$2
  local full_path="$PROJECT_ROOT/$sy_file"
  local base
  base=$(basename "$sy_file")
  local case_dir="$RESULT_DIR/${tag,,}"
  local log_file="$case_dir/$base.log"
  local start_ms
  local end_ms
  local elapsed_ms

  mkdir -p "$case_dir"
  echo -n "[$tag] 测试 $base ... "
  start_ms=$(now_ms)
  if "$VERIFY_ASM" "$full_path" "$case_dir" --run > "$log_file" 2>&1; then
    end_ms=$(now_ms)
    elapsed_ms=$((end_ms - start_ms))
    total_elapsed_ms=$((total_elapsed_ms + elapsed_ms))
    echo -e "${GREEN} 通过${NC} ($(format_ms "$elapsed_ms"))"
    record_pass
  else
    end_ms=$(now_ms)
    elapsed_ms=$((end_ms - start_ms))
    total_elapsed_ms=$((total_elapsed_ms + elapsed_ms))
    echo -e "${RED} 失败${NC} ($(format_ms "$elapsed_ms"))"
    record_fail "$tag" "$base"
  fi
}

run_asm_case() {
  local sy_file=$1
  local tag=$2
  local full_path="$PROJECT_ROOT/$sy_file"
  local base
  base=$(basename "$sy_file")
  local case_dir="$RESULT_DIR/${tag,,}"
  local log_file="$case_dir/$base.log"
  local start_ms
  local end_ms
  local elapsed_ms

  mkdir -p "$case_dir"
  echo -n "[$tag] 测试 $base ... "
  start_ms=$(now_ms)
  if "$VERIFY_ASM" "$full_path" "$case_dir" --run > "$log_file" 2>&1; then
    end_ms=$(now_ms)
    elapsed_ms=$((end_ms - start_ms))
    total_elapsed_ms=$((total_elapsed_ms + elapsed_ms))
    echo -e "${GREEN} 通过${NC} ($(format_ms "$elapsed_ms"))"
    record_pass
  else
    end_ms=$(now_ms)
    elapsed_ms=$((end_ms - start_ms))
    total_elapsed_ms=$((total_elapsed_ms + elapsed_ms))
    echo -e "${RED} 失败${NC} ($(format_ms "$elapsed_ms"))"
    record_fail "$tag" "$base"
  fi
}

echo -e "\n${BLUE}>>> 阶段 1：快速回归${NC}"
for case_file in "${QUICK_IR_CASES[@]}"; do
  run_ir_case "$case_file" "QUICK"
done
run_asm_smoke "test/test_case/functional/simple_add.sy" "ASM"

echo -e "\n${BLUE}>>> 阶段 2：功能测试全量 IR 验证${NC}"
for case_file in "${FUNCTIONAL_CASES[@]}"; do
  run_ir_case "$case_file" "FUNC"
done

if [[ $RUN_PERFORMANCE -eq 1 ]]; then
  echo -e "\n${BLUE}>>> 阶段 3：性能测试全量 IR 验证${NC}"
  for case_file in "${PERFORMANCE_CASES[@]}"; do
    run_ir_case "$case_file" "PERF"
  done
else
  echo -e "\n${YELLOW}>>> 已跳过性能测试组 (--skip-performance)${NC}"
fi

if [[ $RUN_ASM -eq 1 ]]; then
  echo -e "\n${BLUE}>>> 阶段 4：AArch64 汇编 + QEMU 全量验证${NC}"
  for case_file in "${FUNCTIONAL_CASES[@]}"; do
    run_asm_case "$case_file" "ASM-FUNC"
  done
  if [[ $RUN_PERFORMANCE -eq 1 ]]; then
    for case_file in "${PERFORMANCE_CASES[@]}"; do
      run_asm_case "$case_file" "ASM-PERF"
    done
  fi
else
  echo -e "\n${YELLOW}>>> 已跳过 AArch64 汇编/QEMU 验证 (--skip-asm)${NC}"
fi

total_cases=$((passed + failed))

echo -e "\n${BLUE}=========================================================${NC}"
echo -e "${BLUE}                     测试结果汇总                        ${NC}"
echo -e "${BLUE}=========================================================${NC}"
echo -e "总用例数: $total_cases"
echo -e "通过数量: ${GREEN}$passed${NC}"
echo -e "失败数量: ${RED}$failed${NC}"
echo -e "总耗时: $(format_ms "$total_elapsed_ms")"

if [[ $failed -gt 0 ]]; then
  echo -e "\n${RED}失败用例列表:${NC}"
  for item in "${failed_list[@]}"; do
    echo -e " - $item"
  done
  echo -e "\n${YELLOW}建议方案: 请检查 $RESULT_DIR 目录下各阶段日志与生成结果。${NC}"
  exit 1
fi

if [[ $RUN_PERFORMANCE -eq 1 ]]; then
  if [[ $RUN_ASM -eq 1 ]]; then
    echo -e "\n${GREEN}Lab4 IR 与 AArch64/QEMU 全量验证通过。${NC}"
  else
    echo -e "\n${GREEN}Lab4 功能与性能 IR 全量验证通过。${NC}"
  fi
else
  if [[ $RUN_ASM -eq 1 ]]; then
    echo -e "\n${GREEN}Lab4 快速回归、功能 IR 与 AArch64/QEMU 验证通过（性能 IR 已跳过）。${NC}"
  else
    echo -e "\n${GREEN}Lab4 快速回归与功能 IR 全量验证通过（性能组已跳过）。${NC}"
  fi
fi
exit 0
