#!/usr/bin/env bash
# =====================================================================
# `and` / `or` 逻辑运算符测试套件
# ---------------------------------------------------------------------
# 覆盖：
#   1) 真值表（返回操作数本身，Python 语义）
#   2) 优先级：or < and < not < 比较
#   3) 链式（a or b or c / a and b and c）
#   4) 与 if / loop if / func return 组合
#   5) 短路求值：副作用只在需要时发生
#   6) AOT / 解释器一致性（shared + static）
#
# 用法：bash tests/logic_ops/run.sh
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

echo "== 1) 真值表 / 优先级 / 链式 / 控制流组合 =="
check_ok "and/or 语义与优先级" logic.pycp \
	"or_tt True True True" "and_tt True True True" \
	"none_or True" "none_and True" \
	"prec1 True" "prec2 True" "prec3 True" "prec4 True" \
	"cmp True True" "chain_or True" "chain_and True" \
	"if_and True" "loop_or True" "func_guard True True" "LOGIC PASS"

echo "== 2) 短路求值 =="
check_ok "and/or 短路（副作用计数）" shortcircuit.pycp \
	"and_skip True True" "and_eval True True" \
	"or_skip True True" "or_eval True True" \
	"or_chain True True" "and_chain True True" "guard True True" "SHORT PASS"

echo "== 3) AOT / 解释器一致性 =="
if [[ -d "$DIST/include" && -d "$DIST/lib" ]]; then
	cases="$SCRIPT_DIR/logic.pycp|$SCRIPT_DIR/shortcircuit.pycp"
	if cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
		-DWORK_DIR="$REPO_ROOT/build/logic_ops_equiv" \
		-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" >/dev/null 2>&1; then
		echo "[PASS] AOT 一致性：and / or（shared + static）"
		pass=$((pass + 1))
	else
		echo "[FAIL] AOT 一致性：and / or（重跑并显示差异）"
		cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
			-DWORK_DIR="$REPO_ROOT/build/logic_ops_equiv" \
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
