#!/usr/bin/env bash
# =====================================================================
# `match` 匹配表达式测试套件
# ---------------------------------------------------------------------
# 覆盖：
#   1) 四种模式：常量 / 常量 or 列表 / 绑定+守卫 / 裸绑定（默认）
#   2) 常量形态：整数/字符串/None/True/False/负数/常量表达式
#   3) 表达式模式：赋值、参与运算、作函数返回值
#   4) 语句模式：分支体为 { 语句… }（无值），整体作语句
#   5) 错误路径：语句块分支用于表达式位置（编译期）/ 无匹配且无默认（MatchError）
#   6) AOT / 解释器一致性（shared + static）
#
# 注意：match 位于 () [] {} 括号内时换行被抑制（既有词法限制），多分支体
#       无法按行分隔，故需先算到临时变量再传入括号上下文。
#
# 用法：bash tests/match/run.sh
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

echo "== 1) 四种模式与表达式模式 =="
check_ok "常量 / or 列表 / 守卫 / 裸绑定 / 表达式" patterns.pycp \
	"zero True" "small1 True" "small3 True" "neg True" "huge True" "normal True" \
	"str True" "none True" "bool True" "negconst True" "exprconst True" \
	"guard_logic True" "bind_first always: 1" "assign True" "arith True" "PATTERNS PASS"

echo "== 2) 语句模式 =="
check_ok "分支体为 { 语句… }（无值）" statement_mode.pycp \
	"block_multi True" "stmt three" "stmt_loop True" "stmt_default True" "STATEMENT PASS"

echo "== 3) 错误路径 =="
check_reject "语句块分支用于表达式位置 → 编译期报错" err_block_in_expr.pycp \
	"match with statement branches cannot be used as an expression."
check_reject "无匹配且无默认分支 → MatchError" err_no_match.pycp \
	"MatchError" "match expression did not match any branch."

echo "== 4) AOT / 解释器一致性 =="
if [[ -d "$DIST/include" && -d "$DIST/lib" ]]; then
	cases="$SCRIPT_DIR/patterns.pycp|$SCRIPT_DIR/statement_mode.pycp"
	if cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
		-DWORK_DIR="$REPO_ROOT/build/match_equiv" \
		-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" >/dev/null 2>&1; then
		echo "[PASS] AOT 一致性：match 正例（shared + static）"
		pass=$((pass + 1))
	else
		echo "[FAIL] AOT 一致性：match 正例（重跑并显示差异）"
		cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
			-DWORK_DIR="$REPO_ROOT/build/match_equiv" \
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
