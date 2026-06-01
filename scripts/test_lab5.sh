#!/usr/bin/env bash
# Lab5 寄存器分配与后端优化自动化测试脚本
# 主验证链路: emit-asm -> AArch64 链接 -> qemu-aarch64 运行

set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
COMPILER="$PROJECT_ROOT/build/bin/compiler"
VERIFY_ASM="$SCRIPT_DIR/verify_asm.sh"
RESULT_DIR="$PROJECT_ROOT/test/test_result/lab5_final"
RUN_PERFORMANCE=1
SHOW_STATS=1
export SY_QEMU_TIMEOUT="${SY_QEMU_TIMEOUT:-600}"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --skip-performance)
      RUN_PERFORMANCE=0
      ;;
    --no-stats)
      SHOW_STATS=0
      ;;
    *)
      echo "用法: $0 [--skip-performance] [--no-stats]" >&2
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
echo -e "${BLUE}         Lab5 寄存器分配与后端优化自动化测试            ${NC}"
echo -e "${BLUE}=========================================================${NC}"

if [[ ! -x "$COMPILER" ]]; then
  echo -e "${YELLOW}未找到编译器，正在尝试构建...${NC}"
  cmake -S "$PROJECT_ROOT" -B "$PROJECT_ROOT/build" -DCMAKE_BUILD_TYPE=Release > /dev/null
  cmake --build "$PROJECT_ROOT/build" -j "$(nproc)" > /dev/null
fi

mkdir -p "$RESULT_DIR"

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
total_copy_ops=0
total_mem_ops=0
total_stack_ops=0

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

count_pattern() {
  local pattern=$1
  local file=$2
  if [[ ! -f "$file" ]]; then
    printf '0\n'
    return
  fi
  local count
  count=$(grep -E -c "$pattern" "$file" 2>/dev/null || true)
  printf '%s\n' "${count:-0}"
}

collect_asm_stats() {
  local asm_file=$1
  local copies
  local memops
  local stackops
  copies=$(count_pattern '^[[:space:]]*(mov|fmov)[[:space:]]' "$asm_file")
  memops=$(count_pattern '^[[:space:]]*(ldr|str|ldur|stur)[[:space:]]' "$asm_file")
  stackops=$(count_pattern '^[[:space:]]*(ldur|stur)[[:space:]]' "$asm_file")
  printf '%s %s %s\n' "$copies" "$memops" "$stackops"
}

run_case() {
  local sy_file=$1
  local tag=$2
  local case_dir=$3
  local full_path="$PROJECT_ROOT/$sy_file"
  local base
  local stem
  local log_file
  local asm_file
  local start_ms
  local end_ms
  local elapsed_ms
  local copies=0
  local memops=0
  local stackops=0

  base=$(basename "$sy_file")
  stem=${base%.sy}
  log_file="$case_dir/$base.log"
  asm_file="$case_dir/$stem.s"

  mkdir -p "$case_dir"
  echo -n "[$tag] 测试 $base ... "
  start_ms=$(now_ms)
  if "$VERIFY_ASM" "$full_path" "$case_dir" --run > "$log_file" 2>&1; then
    end_ms=$(now_ms)
    elapsed_ms=$((end_ms - start_ms))
    total_elapsed_ms=$((total_elapsed_ms + elapsed_ms))
    if [[ $SHOW_STATS -eq 1 ]]; then
      read -r copies memops stackops < <(collect_asm_stats "$asm_file")
      total_copy_ops=$((total_copy_ops + copies))
      total_mem_ops=$((total_mem_ops + memops))
      total_stack_ops=$((total_stack_ops + stackops))
      echo -e "${GREEN} 通过${NC} ($(format_ms "$elapsed_ms"), copy $copies mem $memops stack $stackops)"
    else
      echo -e "${GREEN} 通过${NC} ($(format_ms "$elapsed_ms"))"
    fi
    record_pass
  else
    end_ms=$(now_ms)
    elapsed_ms=$((end_ms - start_ms))
    total_elapsed_ms=$((total_elapsed_ms + elapsed_ms))
    echo -e "${RED} 失败${NC} ($(format_ms "$elapsed_ms"))"
    record_fail "$tag" "$base"
  fi
}

echo -e "\n${BLUE}>>> 阶段 1：功能测试 AArch64/QEMU 全量验证${NC}"
for case_file in "${FUNCTIONAL_CASES[@]}"; do
  run_case "$case_file" "FUNC" "$RESULT_DIR/functional"
done

if [[ $RUN_PERFORMANCE -eq 1 ]]; then
  echo -e "\n${BLUE}>>> 阶段 2：性能测试 AArch64/QEMU 全量验证${NC}"
  for case_file in "${PERFORMANCE_CASES[@]}"; do
    run_case "$case_file" "PERF" "$RESULT_DIR/performance"
  done
else
  echo -e "\n${YELLOW}>>> 已跳过性能测试组 (--skip-performance)${NC}"
fi

total_cases=$((passed + failed))

echo -e "\n${BLUE}=========================================================${NC}"
echo -e "${BLUE}                     测试结果汇总                        ${NC}"
echo -e "${BLUE}=========================================================${NC}"
echo -e "总用例数: $total_cases"
echo -e "通过数量: ${GREEN}$passed${NC}"
echo -e "失败数量: ${RED}$failed${NC}"
echo -e "总耗时: $(format_ms "$total_elapsed_ms")"
if [[ $SHOW_STATS -eq 1 ]]; then
  echo -e "汇编统计: copy=$total_copy_ops mem=$total_mem_ops stack=$total_stack_ops"
fi

if [[ $failed -gt 0 ]]; then
  echo -e "\n${RED}失败用例列表:${NC}"
  for item in "${failed_list[@]}"; do
    echo -e " - $item"
  done
  echo -e "\n${YELLOW}建议方案: 请检查 $RESULT_DIR 下对应 .s/.stdout/.actual.out/.log 文件。${NC}"
  exit 1
fi

if [[ $RUN_PERFORMANCE -eq 1 ]]; then
  echo -e "\n${GREEN}Lab5 AArch64/QEMU 功能与性能全量验证通过。${NC}"
else
  echo -e "\n${GREEN}Lab5 AArch64/QEMU 功能组验证通过（性能组已跳过）。${NC}"
fi
exit 0
