#!/usr/bin/env bash
# =====================================================================
# `<<` / `>>` 位移运算符测试套件
# ---------------------------------------------------------------------
# 覆盖：
#   1) 基础语义与左结合链式（basic.pycp）
#   2) 优先级：低于 +/- 、高于比较，与 C/Python 一致（precedence.pycp）
#   3) 负左操作数：右移为算术移位、左移为补码回绕（negative.pycp）
#   4) 宽移位（移位数 >= 64）：对齐 Python 截到 int64 的饱和行为（wide.pycp）
#   5) 错误路径：负移位数 -> ValueError；混型/未覆写 -> TypeError
#   6) 魔术方法协议：用户类覆写 __left_shift__ / __right_shift__（magic.pycp）
#   7) AOT / 解释器一致性（shared + static）
#
# 用法：bash tests/shift_ops/run.sh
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

echo "== 1) 基础语义与左结合 =="
check_ok "<< / >> 基础与链式" basic.pycp \
	"lshift True True True" "rshift True True True" "roundtrip True" \
	"chain_l True" "chain_r True" "mixed True True" "cmp True True" \
	"logic True" "BASIC PASS"

echo "== 2) 优先级（低于 +/-、高于比较） =="
check_ok "<< / >> 优先级" precedence.pycp \
	"add_binds_tighter True" "shift_left_of_add True" "sub_binds_tighter True" \
	"shift_takes_wide_rhs True" "above_comparison True" "with_in True" \
	"with_not True" "mul_binds_tighter True" "shift_left_of_div True" "PRECEDENCE PASS"

echo "== 3) 负左操作数 =="
check_ok "算术右移 / 补码左移" negative.pycp \
	"arith_rshift True" "arith_rshift2 True" "arith_rshift3 True" "arith_rshift4 True" \
	"lshift_neg True" "lshift_neg2 True" "mixed_neg True True" "NEGATIVE PASS"

echo "== 4) 宽移位（>= 64） =="
check_ok "宽移位饱和行为" wide.pycp \
	"wide_l_pos True True True" "wide_l_neg True True True" \
	"wide_r_pos True True" "wide_r_neg True True True" \
	"boundary63 True True" "boundary64 True" "WIDE PASS"

echo "== 5) 错误路径 =="
check_reject "负移位数 → ValueError" err_negative_count.pycp \
	"ValueError" "Negative shift count is not supported."
check_reject "混型移位（Integer << Float）→ TypeError" err_type.pycp \
	"TypeError" "Unsupported to left shift."
check_reject "类型未覆写位移魔术方法 → TypeError" err_no_magic.pycp \
	"TypeError" "does not define '__left_shift__'"

echo "== 6) 魔术方法协议 =="
check_ok "用户类覆写 __left_shift__ / __right_shift__" magic.pycp \
	"op_lshift Box(25)" "op_rshift Box(7)" "chain Box(43)" \
	"direct_l Box(21)" "direct_r Box(9)" "int_still True True" "MAGIC PASS"

echo "== 7) AOT / 解释器一致性 =="
if [[ -d "$DIST/include" && -d "$DIST/lib" ]]; then
	cases="$SCRIPT_DIR/basic.pycp|$SCRIPT_DIR/precedence.pycp|$SCRIPT_DIR/negative.pycp|$SCRIPT_DIR/wide.pycp|$SCRIPT_DIR/magic.pycp"
	if cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
		-DWORK_DIR="$REPO_ROOT/build/shift_ops_equiv" \
		-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" >/dev/null 2>&1; then
		echo "[PASS] AOT 一致性：位移运算符（shared + static）"
		pass=$((pass + 1))
	else
		echo "[FAIL] AOT 一致性：位移运算符（重跑并显示差异）"
		cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
			-DWORK_DIR="$REPO_ROOT/build/shift_ops_equiv" \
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
