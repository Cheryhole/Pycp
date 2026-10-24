#!/usr/bin/env bash
# =====================================================================
# `continue` 语句测试套件
# ---------------------------------------------------------------------
# 覆盖：
#   1) loop if（while 语义）中的 continue（while_loop.pycp）
#   2) for ... in 中的 continue（含负步长、空 range、字符串迭代）
#   3) 无限循环表达式 `loop { }` 中的 continue（与带值 break 共存、栈平衡）
#   4) 嵌套循环：continue 只影响最内层（nested.pycp）
#   5) 错误路径：循环外 continue；循环内定义的函数中 continue/break
#   6) AOT / 解释器一致性（shared + static）
#
# 用法：bash tests/continue/run.sh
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

# 单个夹具的运行超时（秒）：防止死循环用例挂住整个套件。
FIXTURE_TIMEOUT=20

check_ok() {
	local name="$1" script="$2"
	shift 2
	local out rc ok=1 e
	out="$(cd "$SCRIPT_DIR" && timeout "$FIXTURE_TIMEOUT" "$PYCP" "$script" 2>&1)"
	rc=$?
	[[ $rc -eq 0 ]] || ok=0
	for e in "$@"; do
		[[ "$out" == *"$e"* ]] || ok=0
	done
	if [[ $ok -eq 1 ]]; then
		echo "[PASS] $name"
		pass=$((pass + 1))
	else
		if [[ $rc -eq 124 ]]; then
			echo "[FAIL] $name（超时 ${FIXTURE_TIMEOUT}s，疑似死循环）"
		else
			echo "[FAIL] $name（exit=$rc）"
		fi
		echo "----- output -----"; echo "$out"; echo "------------------"
		fail=$((fail + 1))
	fi
}

check_reject() {
	local name="$1" script="$2"
	shift 2
	local out rc ok=1 e
	out="$(cd "$SCRIPT_DIR" && timeout "$FIXTURE_TIMEOUT" "$PYCP" "$script" 2>&1)"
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

echo "== 1) loop if（while 语义） =="
check_ok "while 循环中的 continue" while_loop.pycp \
	"skip_one True True" "skip_many True" "zero_iter True True" \
	"no_infinite True True" "WHILE PASS"

echo "== 2) for ... in =="
check_ok "for 循环中的 continue" for_loop.pycp \
	"skip_one True" "skip_many True" "neg_step True" "empty True" \
	"string True" "loop_var True" "FOR PASS"

echo "== 3) 无限循环表达式 loop { } =="
check_ok "loop { } 中的 continue 与带值 break 共存" infinite_loop.pycp \
	"with_break True" "continue_then_break True True" "counter True True" \
	"mixed True True" "stmt_position True" "INFINITE PASS"

echo "== 4) 嵌套循环（只影响最内层） =="
check_ok "continue 仅作用于最内层循环" nested.pycp \
	"two_for True True" "while_for True True" "no_skip_outer True" \
	"three_levels True" "continue_break True" "NESTED PASS"

echo "== 5) 错误路径 =="
check_reject "循环外 continue → 编译期报错" err_outside.pycp \
	"continue is only allowed inside a loop."
check_reject "循环内定义的函数中 continue → 编译期报错" err_in_nested_func_continue.pycp \
	"continue is only allowed inside a loop."
check_reject "循环内定义的函数中 break → 编译期报错（同源既有 bug 回归）" err_in_nested_func_break.pycp \
	"break is only allowed inside a loop."

echo "== 6) AOT / 解释器一致性 =="
if [[ -d "$DIST/include" && -d "$DIST/lib" ]]; then
	cases="$SCRIPT_DIR/while_loop.pycp|$SCRIPT_DIR/for_loop.pycp|$SCRIPT_DIR/infinite_loop.pycp|$SCRIPT_DIR/nested.pycp"
	if cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
		-DWORK_DIR="$REPO_ROOT/build/continue_equiv" \
		-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" >/dev/null 2>&1; then
		echo "[PASS] AOT 一致性：continue（shared + static）"
		pass=$((pass + 1))
	else
		echo "[FAIL] AOT 一致性：continue（重跑并显示差异）"
		cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
			-DWORK_DIR="$REPO_ROOT/build/continue_equiv" \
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
