#!/usr/bin/env bash
# =====================================================================
# `pycp.range` 测试套件
# ---------------------------------------------------------------------
# 覆盖：
#   1) 三种调用形式：range(stop) / range(start, stop) / range(start, stop, step)
#   2) 负步长（降序）与空范围（方向不匹配 / 端点相等）
#   3) 可重复迭代（同一 range 对象连续两次遍历得到完整相同序列）
#   4) length() 与下标（含负索引）
#   5) `in` 成员测试（经 __contains__ 的迭代回退）
#   6) 错误路径：step==0 → ValueError；非 Integer → TypeError；
#      参数个数不在 1..3 → TypeError；下标越界（正/负）→ IndexError
#   7) AOT / 解释器一致性（正例，shared + static）
#
# 配套：range 类型的实现见 src/object/PycpRange.{hpp,cpp}，
#       注册见 src/stdlib/pycp/src/PycpModule.cpp。
#
# 用法：bash tests/pycp_range/run.sh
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

echo "== 1) 三种调用形式 / 负步长 / 空范围 / 可重复迭代 =="
check_ok "range(stop|start,stop|start,stop,step) / 负步长 / 空 / 可重复迭代" iterate.pycp \
	"form1 True" "form2 True" "form3 True" "negstep True" \
	"empty_up True" "empty_down True" "empty_eq True" \
	"reiter1 True" "reiter2 True" "ITERATE PASS"

echo "== 2) length() 与下标（含负索引） =="
check_ok "length / 正负索引 / 空范围 boolean" length_index.pycp \
	"length True" "first True" "mid True" "last True" "neg1 True" "neg5 True" \
	"len_form1 True" "len_form2 True" "len_neg True" "len_empty True" \
	"bool_empty True" "bool_nonempty True" "LENGTH PASS"

echo "== 3) in 成员测试 =="
check_ok "x in pycp.range(...) 命中/未命中（含负步长）" membership.pycp \
	"in_hit True" "in_miss False" "in_first True" "in_last True" \
	"in_neg_hit True" "in_neg_miss False" "MEMBERSHIP PASS"

echo "== 4) 错误路径 =="
check_reject "step == 0 → ValueError" err_step_zero.pycp \
	"ValueError" "must not be zero"
check_reject "非 Integer 参数 → TypeError" err_type.pycp \
	"TypeError" "must be an Integer"
check_reject "参数个数不在 1..3 → TypeError" err_arity.pycp \
	"TypeError" "expected 1 to 3 arguments"
check_reject "正索引越界 → IndexError" err_index.pycp \
	"IndexError" "out of range"
check_reject "负索引越界 → IndexError" err_neg_index.pycp \
	"IndexError" "out of range"

echo "== 5) AOT / 解释器一致性 =="
if [[ -d "$DIST/include" && -d "$DIST/lib" ]]; then
	cases="$SCRIPT_DIR/iterate.pycp|$SCRIPT_DIR/length_index.pycp|$SCRIPT_DIR/membership.pycp"
	if cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
		-DWORK_DIR="$REPO_ROOT/build/pycp_range_equiv" \
		-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" >/dev/null 2>&1; then
		echo "[PASS] AOT 一致性：pycp.range 正例（shared + static）"
		pass=$((pass + 1))
	else
		echo "[FAIL] AOT 一致性：pycp.range 正例（重跑并显示差异）"
		cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
			-DWORK_DIR="$REPO_ROOT/build/pycp_range_equiv" \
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
