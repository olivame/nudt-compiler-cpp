#!/usr/bin/env bash
# Lab4 优化/无优化对比脚本
# 目标：
# 1. 同时验证优化版和 --disable-ir-opt 基线版语义正确；
# 2. 对比 IR 是否发生可观察变化；
# 3. 汇总 IR 规模与运行时间变化，辅助判断是否只是“假成功”。
#
# 说明：
# - 当前后端的 --emit-asm 路径默认不接 Lab4 IR 优化，因此这里只比较 IR 链路。
# - 若所有测试用例的优化版 IR 与基线版 IR 完全一致，脚本会返回非零，提示进一步检查接线。

set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
COMPILER="$PROJECT_ROOT/build/bin/compiler"
RESULT_DIR="$PROJECT_ROOT/test/test_result/lab4_compare"
RUN_PERFORMANCE=1
REPEAT="${LAB4_COMPARE_REPEAT:-1}"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --skip-performance)
      RUN_PERFORMANCE=0
      ;;
    --repeat)
      shift
      if [[ $# -eq 0 || ! "$1" =~ ^[1-9][0-9]*$ ]]; then
        echo "用法: $0 [--skip-performance] [--repeat N]" >&2
        exit 1
      fi
      REPEAT="$1"
      ;;
    *)
      echo "用法: $0 [--skip-performance] [--repeat N]" >&2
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
echo -e "${BLUE}          Lab4 优化/无优化 IR 对比验证脚本               ${NC}"
echo -e "${BLUE}=========================================================${NC}"
echo "重复执行次数: $REPEAT"
echo "说明: 仅比较 IR 链路；当前 --emit-asm 默认不接 Lab4 IR 优化。"

rebuild_compiler() {
  cmake -S "$PROJECT_ROOT" -B "$PROJECT_ROOT/build" -DCMAKE_BUILD_TYPE=Release > /dev/null
  cmake --build "$PROJECT_ROOT/build" -j "$(nproc)" > /dev/null
}

if [[ ! -x "$COMPILER" ]]; then
  echo -e "${YELLOW}未找到编译器，正在尝试构建...${NC}"
  rebuild_compiler
fi

if ! "$COMPILER" --help 2>&1 | grep -q -- '--disable-ir-opt'; then
  echo -e "${YELLOW}检测到当前编译器尚未包含 --disable-ir-opt，正在重建...${NC}"
  rebuild_compiler
fi

if ! "$COMPILER" --help 2>&1 | grep -q -- '--disable-ir-opt'; then
  echo "当前编译器仍不支持 --disable-ir-opt，请确认相关源码修改已编译进 build/bin/compiler。" >&2
  exit 1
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
changed_cases=0
unchanged_cases=0
failed_list=()

total_opt_ms=0
total_noopt_ms=0
total_opt_ir_lines=0
total_noopt_ir_lines=0
total_opt_memops=0
total_noopt_memops=0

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

calc_speedup() {
  local baseline_ms=$1
  local opt_ms=$2
  if [[ "$opt_ms" -le 0 ]]; then
    printf 'n/a'
    return
  fi
  awk -v b="$baseline_ms" -v o="$opt_ms" 'BEGIN { printf "%.2fx", b / o }'
}

compile_ir_to_obj() {
  local ir_file=$1
  local obj_file=$2

  if command -v llc >/dev/null 2>&1; then
    llc -filetype=obj "$ir_file" -o "$obj_file"
    return
  fi

  if command -v clang >/dev/null 2>&1; then
    clang -c "$ir_file" -o "$obj_file"
    return
  fi

  echo "未找到 llc 或 clang，无法把 IR 编译为目标文件。" >&2
  return 1
}

count_ir_lines() {
  local ir_file=$1
  awk 'NF > 0 && $1 !~ /^;/ { count++ } END { print count + 0 }' "$ir_file"
}

count_ir_memops() {
  local ir_file=$1
  local alloca_count=0
  local load_count=0
  local store_count=0

  alloca_count=$(grep -c '\balloca\b' "$ir_file" || true)
  load_count=$(grep -c '\bload\b' "$ir_file" || true)
  store_count=$(grep -c '\bstore\b' "$ir_file" || true)
  printf '%s\n' "$((alloca_count + load_count + store_count))"
}

run_executable() {
  local exe=$1
  local stdin_file=$2
  local stdout_file=$3
  local actual_file=$4
  local expected_file=$5
  local elapsed_var=$6

  local run_idx
  local status=0
  local elapsed_ms=0
  local single_start_ms
  local single_end_ms
  local tmp_stdout
  local tmp_actual

  : > "$stdout_file"
  : > "$actual_file"

  for ((run_idx = 1; run_idx <= REPEAT; ++run_idx)); do
    tmp_stdout="${stdout_file}.run${run_idx}"
    tmp_actual="${actual_file}.run${run_idx}"

    set +e
    single_start_ms=$(now_ms)
    if [[ -f "$stdin_file" ]]; then
      "$exe" < "$stdin_file" > "$tmp_stdout"
    else
      "$exe" > "$tmp_stdout"
    fi
    status=$?
    single_end_ms=$(now_ms)
    set -e

    elapsed_ms=$((elapsed_ms + single_end_ms - single_start_ms))

    {
      cat "$tmp_stdout"
      if [[ -s "$tmp_stdout" ]] && (( $(tail -c 1 "$tmp_stdout" | wc -l) == 0 )); then
        printf '\n'
      fi
      printf '%s\n' "$status"
    } > "$tmp_actual"

    if [[ "$run_idx" -eq 1 ]]; then
      mv "$tmp_stdout" "$stdout_file"
      mv "$tmp_actual" "$actual_file"
    else
      if ! diff -q -b -B "$actual_file" "$tmp_actual" > /dev/null 2>&1; then
        echo "重复运行结果不稳定: $exe (run $run_idx)" >&2
        return 1
      fi
      rm -f "$tmp_stdout" "$tmp_actual"
    fi
  done

  if [[ -f "$expected_file" ]]; then
    if ! diff -u -b -B "$expected_file" "$actual_file" > /dev/null 2>&1; then
      echo "输出不匹配: $expected_file" >&2
      echo "实际输出已保存: $actual_file" >&2
      return 1
    fi
  fi

  printf -v "$elapsed_var" '%s' "$elapsed_ms"
}

compare_case() {
  local sy_file=$1
  local tag=$2
  local full_path="$PROJECT_ROOT/$sy_file"
  local base
  local stem
  local input_dir
  local case_root
  local opt_dir
  local noopt_dir
  local stdin_file
  local expected_file
  local sylib
  local opt_ir
  local noopt_ir
  local opt_obj
  local noopt_obj
  local opt_exe
  local noopt_exe
  local opt_stdout
  local noopt_stdout
  local opt_actual
  local noopt_actual
  local opt_log
  local noopt_log
  local opt_ms=0
  local noopt_ms=0
  local opt_ir_lines=0
  local noopt_ir_lines=0
  local opt_memops=0
  local noopt_memops=0
  local changed_mark="same"
  local speedup="n/a"
  local status=0

  base=$(basename "$sy_file")
  stem=${base%.sy}
  input_dir=$(dirname "$full_path")
  case_root="$RESULT_DIR/${tag,,}/$stem"
  opt_dir="$case_root/opt"
  noopt_dir="$case_root/noopt"
  stdin_file="$input_dir/$stem.in"
  expected_file="$input_dir/$stem.out"
  sylib="$PROJECT_ROOT/sylib/sylib.c"
  opt_ir="$opt_dir/$stem.ll"
  noopt_ir="$noopt_dir/$stem.ll"
  opt_obj="$opt_dir/$stem.o"
  noopt_obj="$noopt_dir/$stem.o"
  opt_exe="$opt_dir/$stem"
  noopt_exe="$noopt_dir/$stem"
  opt_stdout="$opt_dir/$stem.stdout"
  noopt_stdout="$noopt_dir/$stem.stdout"
  opt_actual="$opt_dir/$stem.actual.out"
  noopt_actual="$noopt_dir/$stem.actual.out"
  opt_log="$opt_dir/$stem.log"
  noopt_log="$noopt_dir/$stem.log"

  mkdir -p "$opt_dir" "$noopt_dir"
  echo -n "[$tag] 对比 $base ... "

  (
    set -euo pipefail
    "$COMPILER" --emit-ir "$full_path" > "$opt_ir"
    compile_ir_to_obj "$opt_ir" "$opt_obj"
    if [[ -f "$sylib" ]]; then
      clang "$opt_obj" "$sylib" -o "$opt_exe"
    else
      clang "$opt_obj" -o "$opt_exe"
    fi
    run_executable "$opt_exe" "$stdin_file" "$opt_stdout" "$opt_actual" "$expected_file" opt_ms
    printf 'elapsed_ms=%s\n' "$opt_ms"
  ) > "$opt_log" 2>&1 || status=$?
  if [[ $status -ne 0 ]]; then
    echo -e "${RED}优化版失败${NC}"
    ((failed++)) || true
    failed_list+=("[$tag] $base (opt)")
    return
  fi

  status=0
  (
    set -euo pipefail
    "$COMPILER" --emit-ir --disable-ir-opt "$full_path" > "$noopt_ir"
    compile_ir_to_obj "$noopt_ir" "$noopt_obj"
    if [[ -f "$sylib" ]]; then
      clang "$noopt_obj" "$sylib" -o "$noopt_exe"
    else
      clang "$noopt_obj" -o "$noopt_exe"
    fi
    run_executable "$noopt_exe" "$stdin_file" "$noopt_stdout" "$noopt_actual" "$expected_file" noopt_ms
    printf 'elapsed_ms=%s\n' "$noopt_ms"
  ) > "$noopt_log" 2>&1 || status=$?
  if [[ $status -ne 0 ]]; then
    echo -e "${RED}基线版失败${NC}"
    ((failed++)) || true
    failed_list+=("[$tag] $base (noopt)")
    return
  fi

  if ! diff -q -b -B "$opt_actual" "$noopt_actual" > /dev/null 2>&1; then
    echo -e "${RED}优化/基线输出不一致${NC}"
    ((failed++)) || true
    failed_list+=("[$tag] $base (mismatch)")
    return
  fi

  opt_ms=$(sed -n 's/^elapsed_ms=//p' "$opt_log" | tail -n 1)
  noopt_ms=$(sed -n 's/^elapsed_ms=//p' "$noopt_log" | tail -n 1)
  opt_ir_lines=$(count_ir_lines "$opt_ir")
  noopt_ir_lines=$(count_ir_lines "$noopt_ir")
  opt_memops=$(count_ir_memops "$opt_ir")
  noopt_memops=$(count_ir_memops "$noopt_ir")

  if cmp -s "$opt_ir" "$noopt_ir"; then
    ((unchanged_cases++)) || true
  else
    changed_mark="diff"
    ((changed_cases++)) || true
  fi

  total_opt_ms=$((total_opt_ms + opt_ms))
  total_noopt_ms=$((total_noopt_ms + noopt_ms))
  total_opt_ir_lines=$((total_opt_ir_lines + opt_ir_lines))
  total_noopt_ir_lines=$((total_noopt_ir_lines + noopt_ir_lines))
  total_opt_memops=$((total_opt_memops + opt_memops))
  total_noopt_memops=$((total_noopt_memops + noopt_memops))

  speedup=$(calc_speedup "$noopt_ms" "$opt_ms")
  echo -e "${GREEN}通过${NC} IR:${changed_mark} lines ${noopt_ir_lines}->${opt_ir_lines} memops ${noopt_memops}->${opt_memops} time $(format_ms "$noopt_ms")->$(format_ms "$opt_ms") speedup ${speedup}"
  ((passed++)) || true
}

echo -e "\n${BLUE}>>> 阶段 1：快速回归对比${NC}"
for case_file in "${QUICK_IR_CASES[@]}"; do
  compare_case "$case_file" "QUICK"
done

echo -e "\n${BLUE}>>> 阶段 2：功能测试全量对比${NC}"
for case_file in "${FUNCTIONAL_CASES[@]}"; do
  compare_case "$case_file" "FUNC"
done

if [[ $RUN_PERFORMANCE -eq 1 ]]; then
  echo -e "\n${BLUE}>>> 阶段 3：性能测试全量对比${NC}"
  for case_file in "${PERFORMANCE_CASES[@]}"; do
    compare_case "$case_file" "PERF"
  done
else
  echo -e "\n${YELLOW}>>> 已跳过性能测试组 (--skip-performance)${NC}"
fi

total_cases=$((passed + failed))

echo -e "\n${BLUE}=========================================================${NC}"
echo -e "${BLUE}                     对比结果汇总                        ${NC}"
echo -e "${BLUE}=========================================================${NC}"
echo "总用例数: $total_cases"
echo -e "通过数量: ${GREEN}$passed${NC}"
echo -e "失败数量: ${RED}$failed${NC}"
echo "IR 发生变化的用例数: $changed_cases"
echo "IR 完全不变的用例数: $unchanged_cases"
echo "累计 IR 行数: noopt=$total_noopt_ir_lines opt=$total_opt_ir_lines"
echo "累计内存操作数(alloca/load/store): noopt=$total_noopt_memops opt=$total_opt_memops"
echo "累计运行时间: noopt=$(format_ms "$total_noopt_ms") opt=$(format_ms "$total_opt_ms") speedup=$(calc_speedup "$total_noopt_ms" "$total_opt_ms")"

if [[ $failed -gt 0 ]]; then
  echo -e "\n${RED}失败用例列表:${NC}"
  for item in "${failed_list[@]}"; do
    echo " - $item"
  done
  echo -e "\n${YELLOW}建议: 检查 $RESULT_DIR 下各 case 的 opt/noopt 结果文件与日志。${NC}"
  exit 1
fi

if [[ $changed_cases -eq 0 ]]; then
  echo -e "\n${YELLOW}警告: 所有测试用例的优化版 IR 与无优化基线完全一致。${NC}"
  echo -e "${YELLOW}这通常意味着 Lab4 优化没有真正接入，或测试样例没有覆盖到优化点。${NC}"
  exit 2
fi

echo -e "\n${GREEN}Lab4 优化/无优化对比完成，语义一致且存在可观察 IR 差异。${NC}"
exit 0
