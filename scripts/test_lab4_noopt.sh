#!/usr/bin/env bash
# Lab4 无优化基线自动化测试脚本
# 与 scripts/test_lab4.sh 使用相同用例、相同 IR 验证链路和相同语义判定标准，
# 唯一区别是调用编译器时追加 --disable-ir-opt，用于对比 Lab4 优化前后的运行时间。

set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
COMPILER="$PROJECT_ROOT/build/bin/compiler"
VERIFY_ASM="$SCRIPT_DIR/verify_asm.sh"
RESULT_DIR="$PROJECT_ROOT/test/test_result/lab4_noopt"
RUN_PERFORMANCE=1

while [[ $# -gt 0 ]]; do
  case "$1" in
    --skip-performance)
      RUN_PERFORMANCE=0
      ;;
    *)
      echo "用法: $0 [--skip-performance]" >&2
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
echo -e "${BLUE}         Lab4 无优化基线自动化测试（IR 链路）            ${NC}"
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
  local input_dir
  local base
  local stem
  local case_dir
  local out_file
  local obj
  local exe
  local stdout_file
  local actual_file
  local stdin_file
  local expected_file
  local log_file
  local start_ms
  local end_ms
  local elapsed_ms
  local status
  local script_dir
  local sylib

  input_dir=$(dirname "$full_path")
  base=$(basename "$sy_file")
  stem=${base%.sy}
  case_dir="$RESULT_DIR/${tag,,}"
  out_file="$case_dir/$stem.ll"
  obj="$case_dir/$stem.o"
  exe="$case_dir/$stem"
  stdout_file="$case_dir/$stem.stdout"
  actual_file="$case_dir/$stem.actual.out"
  stdin_file="$input_dir/$stem.in"
  expected_file="$input_dir/$stem.out"
  log_file="$case_dir/$base.log"
  script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
  sylib="$script_dir/../sylib/sylib.c"

  mkdir -p "$case_dir"
  echo -n "[$tag] 测试 $base ... "
  start_ms=$(now_ms)

  (
    set -euo pipefail
    "$COMPILER" --emit-ir --disable-ir-opt "$full_path" > "$out_file"
    echo "IR 已生成: $out_file"

    if ! command -v llc >/dev/null 2>&1; then
      echo "未找到 llc，无法运行 IR。请安装 LLVM。" >&2
      exit 1
    fi
    if ! command -v clang >/dev/null 2>&1; then
      echo "未找到 clang，无法链接可执行文件。请安装 LLVM/Clang。" >&2
      exit 1
    fi

    llc -filetype=obj "$out_file" -o "$obj"
    if [[ -f "$sylib" ]]; then
      clang "$obj" "$sylib" -o "$exe"
    else
      echo "警告：未找到运行库 sylib.c，尝试直接链接..." >&2
      clang "$obj" -o "$exe"
    fi

    echo "运行 $exe ..."
    set +e
    if [[ -f "$stdin_file" ]]; then
      "$exe" < "$stdin_file" > "$stdout_file"
    else
      "$exe" > "$stdout_file"
    fi
    status=$?
    set -e

    cat "$stdout_file"
    if [[ -s "$stdout_file" ]] && (( $(tail -c 1 "$stdout_file" | wc -l) == 0 )); then
      printf '\n'
    fi
    echo "退出码: $status"
    {
      cat "$stdout_file"
      if [[ -s "$stdout_file" ]] && (( $(tail -c 1 "$stdout_file" | wc -l) == 0 )); then
        printf '\n'
      fi
      printf '%s\n' "$status"
    } > "$actual_file"

    if [[ -f "$expected_file" ]]; then
      if diff -u -b -B "$expected_file" "$actual_file"; then
        echo "输出匹配: $expected_file"
      else
        echo "输出不匹配: $expected_file" >&2
        echo "实际输出已保存: $actual_file" >&2
        exit 1
      fi
    else
      echo "未找到预期输出文件，跳过比对: $expected_file"
    fi
  ) > "$log_file" 2>&1
  status=$?

  end_ms=$(now_ms)
  elapsed_ms=$((end_ms - start_ms))
  total_elapsed_ms=$((total_elapsed_ms + elapsed_ms))

  if [[ $status -eq 0 ]]; then
    echo -e "${GREEN} 通过${NC} ($(format_ms "$elapsed_ms"))"
    record_pass
  else
    echo -e "${RED} 失败${NC} ($(format_ms "$elapsed_ms"))"
    record_fail "$tag" "$base"
  fi
}

run_asm_smoke() {
  local sy_file=$1
  local tag=$2
  local full_path="$PROJECT_ROOT/$sy_file"
  local base
  local case_dir
  local log_file
  local start_ms
  local end_ms
  local elapsed_ms

  base=$(basename "$sy_file")
  case_dir="$RESULT_DIR/${tag,,}"
  log_file="$case_dir/$base.log"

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

echo -e "\n${BLUE}>>> 阶段 1：快速回归（无优化基线）${NC}"
for case_file in "${QUICK_IR_CASES[@]}"; do
  run_ir_case "$case_file" "QUICK"
done
run_asm_smoke "test/test_case/functional/simple_add.sy" "ASM"

echo -e "\n${BLUE}>>> 阶段 2：功能测试全量 IR 验证（无优化基线）${NC}"
for case_file in "${FUNCTIONAL_CASES[@]}"; do
  run_ir_case "$case_file" "FUNC"
done

if [[ $RUN_PERFORMANCE -eq 1 ]]; then
  echo -e "\n${BLUE}>>> 阶段 3：性能测试全量 IR 验证（无优化基线）${NC}"
  for case_file in "${PERFORMANCE_CASES[@]}"; do
    run_ir_case "$case_file" "PERF"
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

if [[ $failed -gt 0 ]]; then
  echo -e "\n${RED}失败用例列表:${NC}"
  for item in "${failed_list[@]}"; do
    echo -e " - $item"
  done
  echo -e "\n${YELLOW}建议方案: 请检查 $RESULT_DIR 目录下各阶段日志与生成结果。${NC}"
  exit 1
fi

if [[ $RUN_PERFORMANCE -eq 1 ]]; then
  echo -e "\n${GREEN}Lab4 无优化基线功能与性能 IR 全量验证通过。${NC}"
else
  echo -e "\n${GREEN}Lab4 无优化基线快速回归与功能 IR 全量验证通过（性能组已跳过）。${NC}"
fi
exit 0
