#!/usr/bin/env bash
# =====================================================================
# `loop` 循环与 Rust 风格 `break <value>` 测试套件
# ---------------------------------------------------------------------
# 覆盖：
#   1) `loop { ... }`（等价 while true）+ `break` 退出（作语句）
#   2) `loop { ... }` 是**表达式**：值 = `break <值>`；`break`（无值）→ None
#   3) `loop` 表达式参与更大的表达式（如 `1 + loop { break 41 }`）
#   4) 嵌套：内层带值 break 只退出内层，外层继续
#   5) `loop if <cond> { }`（原 `repeat if`）的 while 语义与零次执行
#   6) 错误路径：`loop if`/`for` 内带值 break → 编译期报错；
#      循环外 break → 编译期报错
#   7) AOT / 解释器一致性（正例，shared + static）
#
# 配套：语法见 src/parser/PycpParser.y（loop_statement / loop_expression /
#       break_statement），codegen 见 src/codegen/PycpCodegen.cpp（LoopCtx）。
#
# 用法：bash tests/loop_expr/run.sh
# =====================================================================
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
DIST="$REPO_ROOT/build/dist"
[[ -x "$PYCP" ]] || PYCP="$REPO_ROOT/build/pycp.exe"

if [[ ! -x "$PYCP" ]]; then
	echo "ERROR: 找不到可执行文件 $PYCP（请先执行 cmake --build build）" >&2
	exit 2
fi

pass=0
fail=0

# 正向：退出码为 0 且输出包含全部期望片段。
check_ok() {
	local name="$1" script="$2"
	shift 2
	local out rc ok=1 e
	out="$(cd "$SCRIPT_DIR" && "$PYCP" "$script" 2>&1)"
	rc=$?
	[[ $rc -eq 0 ]] || ok=0
	for e in "$@"; do
		[[ "$out" == *"$e"* ]] || ok=0
	done
	if [[ $ok -eq 1 ]]; then
		echo "[PASS] $name"
		pass=$((pass + 1))
	else
		echo "[FAIL] $name（exit=$rc）"
		echo "----- output -----"; echo "$out"; echo "------------------"
		fail=$((fail + 1))
	fi
}

# 失败：退出码非零，且输出包含全部期望片段。
check_reject() {
	local name="$1" script="$2"
	shift 2
	local out rc ok=1 e
	out="$(cd "$SCRIPT_DIR" && "$PYCP" "$script" 2>&1)"
	rc=$?
	[[ $rc -ne 0 ]] || ok=0
	for e in "$@"; do
		[[ "$out" == *"$e"* ]] || ok=0
	done
	if [[ $ok -eq 1 ]]; then
		echo "[PASS] $name"
		pass=$((pass + 1))
	else
		echo "[FAIL] $name（exit=$rc，期望被拒）"
		echo "----- output -----"; echo "$out"; echo "------------------"
		fail=$((fail + 1))
	fi
}

echo "== 1) loop { } 表达式与 break 值 =="
check_ok "loop 值/None/语句用法/嵌套/参与表达式" loop_value.pycp \
	"value True" "none True" "statement True" "nested True" \
	"in_expr True" "loop_if_break True" "LOOP VALUE PASS"

echo "== 2) loop if（条件循环） =="
check_ok "loop if 的 while 语义与零次执行、嵌套" loop_if.pycp \
	"while_sum True" "skip True" "inner_done True" "LOOP IF PASS"

echo "== 3) 错误路径 =="
check_reject "loop if 内带值 break → 编译期报错" err_break_value_loop_if.pycp \
	"break with a value is only allowed inside a 'loop { }' loop."
check_reject "for 内带值 break → 编译期报错" err_break_value_for.pycp \
	"break with a value is only allowed inside a 'loop { }' loop."
check_reject "循环外 break → 编译期报错" err_break_outside.pycp \
	"break is only allowed inside a loop."

echo "== 4) AOT / 解释器一致性 =="
if [[ -d "$DIST/include" && -d "$DIST/lib" ]]; then
	cases="$SCRIPT_DIR/loop_value.pycp|$SCRIPT_DIR/loop_if.pycp"
	if cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
		-DWORK_DIR="$REPO_ROOT/build/loop_expr_equiv" \
		-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" >/dev/null 2>&1; then
		echo "[PASS] AOT 一致性：loop / break value（shared + static）"
		pass=$((pass + 1))
	else
		echo "[FAIL] AOT 一致性：loop / break value（重跑并显示差异）"
		cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
			-DWORK_DIR="$REPO_ROOT/build/loop_expr_equiv" \
			-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" 2>&1 | tail -50
		fail=$((fail + 1))
	fi
else
	echo "[SKIP] 缺少 $DIST（先执行 cmake --build build --target pycp-dist）"
fi

echo "==================================="
echo "PASS=$pass  FAIL=$fail"
if [[ $fail -gt 0 ]]; then
	exit 1
fi
exit 0
