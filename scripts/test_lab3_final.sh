#!/usr/bin/env bash
# Lab3 指令选择与汇编生成 - 最终全量测试脚本
# 整合了所有阶段的测试，参考 verify_asm.sh 官方逻辑

set -uo pipefail

# 路径配置
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(dirname "$SCRIPT_DIR")"
COMPILER="$PROJECT_ROOT/build/bin/compiler"
VERIFY_ASM="$SCRIPT_DIR/verify_asm.sh"
RESULT_DIR="$PROJECT_ROOT/test/test_result/lab3_final"
export SY_QEMU_TIMEOUT="${SY_QEMU_TIMEOUT:-600}"

# 颜色输出
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m'

echo -e "${BLUE}=========================================================${NC}"
echo -e "${BLUE}         Lab3 全量指令选择与汇编生成自动化测试           ${NC}"
echo -e "${BLUE}=========================================================${NC}"

# 1. 环境检查与自动构建
if [[ ! -x "$COMPILER" ]]; then
    echo -e "${YELLOW}未找到编译器，正在尝试构建...${NC}"
    cmake -S "$PROJECT_ROOT" -B "$PROJECT_ROOT/build" -DCMAKE_BUILD_TYPE=Release > /dev/null
    cmake --build "$PROJECT_ROOT/build" -j "$(nproc)" > /dev/null
fi

mkdir -p "$RESULT_DIR"

# 2. 定义官方 21 个测试用例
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

# 3. 测试函数
run_test() {
    local sy_file=$1
    local type=$2
    local full_path="$PROJECT_ROOT/$sy_file"
    local base=$(basename "$sy_file")
    local log_file="$RESULT_DIR/$base.log"
    local start_ms
    local end_ms
    local elapsed_ms
    
    echo -n "[$type] 测试 $base ... "
    
    if [[ ! -f "$full_path" ]]; then
        echo -e "${RED}找不到文件${NC}"
        return
    fi

    # 调用官方脚本进行验证
    # 使用绝对路径，彻底避免路径解析问题
    start_ms=$(now_ms)
    if "$VERIFY_ASM" "$full_path" "$RESULT_DIR" --run > "$log_file" 2>&1; then
        end_ms=$(now_ms)
        elapsed_ms=$((end_ms - start_ms))
        total_elapsed_ms=$((total_elapsed_ms + elapsed_ms))
        echo -e "${GREEN} 通过${NC} ($(format_ms "$elapsed_ms"))"
        ((passed++)) || true
    else
        end_ms=$(now_ms)
        elapsed_ms=$((end_ms - start_ms))
        total_elapsed_ms=$((total_elapsed_ms + elapsed_ms))
        echo -e "${RED} 失败${NC} ($(format_ms "$elapsed_ms"))"
        ((failed++)) || true
        failed_list+=("$base")
    fi
}

# 4. 执行批量测试
echo -e "\n${BLUE}>>> 运行功能测试 (Functional)...${NC}"
for f in "${FUNCTIONAL_CASES[@]}"; do run_test "$f" "FUNC"; done

echo -e "\n${BLUE}>>> 运行性能测试 (Performance)...${NC}"
for p in "${PERFORMANCE_CASES[@]}"; do run_test "$p" "PERF"; done

# 5. 结果汇总与分析
echo -e "\n${BLUE}=========================================================${NC}"
echo -e "${BLUE}                     测试结果汇总                        ${NC}"
echo -e "${BLUE}=========================================================${NC}"
echo -e "总用例数: 21"
echo -e "通过数量: ${GREEN}$passed${NC}"
echo -e "失败数量: ${RED}$failed${NC}"
echo -e "总耗时: $(format_ms "$total_elapsed_ms")"

if [[ $failed -gt 0 ]]; then
    echo -e "\n${RED}失败用例列表:${NC}"
    for item in "${failed_list[@]}"; do
        echo -e " - $item"
    done
    echo -e "\n${YELLOW}建议方案: 请检查 $RESULT_DIR 目录下的 .s 汇编文件以及 .stdout 运行输出进行调试。${NC}"
    exit 1
else
    echo -e "\n${GREEN}Lab3 所有官方用例验证通过！${NC}"
    exit 0
fi
