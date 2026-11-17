#!/usr/bin/env bash
# =====================================================================
# `sstream` 标准库测试套件（C++ std::stringstream 的 Pycp 等价物）
# ---------------------------------------------------------------------
# 覆盖：
#   1) 基础行为：构造、<< 写入、str/length/empty、print 显示、insp（basic.pycp）
#   2) 链式：<< 返回自身，一次连写多种类型（chaining.pycp）
#   3) 多类型右值：内置类型 + 用户类经 __string__（types.pycp）
#   4) clear()：清空、返回自身、可重写、幂等（clear.pycp）
#   5) 构造器：0 参 / 1 参初始内容（ctor.pycp）
#   6) 错误路径：构造器类型/个数、__string__ 返回非 String、旧模块名
#   7) AOT / 解释器一致性（shared + static）
#
# 用法：bash tests/sstream/run.sh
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

# 单个夹具的运行超时（秒）：防止意外死循环挂住整个套件。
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

echo "== 1) 基础行为 =="
check_ok "构造 / << / str / length / empty / print / insp" basic.pycp \
	"empty0 True 0" "str 123" "len 3 False" "print 123" \
	"magic_str 123" "magic_raw 123" "insp_str True True" "BASIC PASS"

echo "== 2) 链式 =="
check_ok "<< 返回自身，支持链式" chaining.pycp \
	"chain a12.5True|" "same_as_stepwise True" "magic_chain xy" \
	"chain_then_method 4" "empty_chain True 0" "CHAINING PASS"

echo "== 3) 多类型右值 =="
check_ok "任意对象经 __string__ 入流" types.pycp \
	"builtin True|1.5|[1, 2]|s|" "user P(7)!P(0)" "map_len True" \
	"utf8 中文abc 9" "TYPES PASS"

echo "== 4) clear() =="
check_ok "清空 / 返回自身 / 可重写 / 幂等" clear.pycp \
	"before hello world 11 False" "after True 0 True" "returns_self True True" \
	"rewrite again 5" "clear_then_chain xy" "idempotent True 0" "CLEAR PASS"

echo "== 5) 构造器 =="
check_ok "0 参空流 / 1 参初始内容" ctor.pycp \
	"empty True 0 True" "init abc 3 False" "append_after_init abcdef 6" \
	"empty_init True True" "utf8_init 中文 6" "CTOR PASS"

echo "== 6) 错误路径 =="
check_reject "构造器实参非 String → TypeError" err_ctor_type.pycp \
	"TypeError" "StringStream(): argument must be a String."
check_reject "构造器实参个数 > 1 → TypeError" err_ctor_arity.pycp \
	"TypeError" "StringStream expected 0 to 1 arguments, got 2."
check_reject "__string__ 返回非 String → TypeError" err_shift_result.pycp \
	"TypeError" "StringStream <<: __string__ did not return a String."
check_reject "旧名/笔误模块名 → ImportError" err_old_module_name.pycp \
	"ImportError" "No module named 'string_stream'."

echo "== 7) AOT / 解释器一致性 =="
if [[ -d "$DIST/include" && -d "$DIST/lib" ]]; then
	cases="$SCRIPT_DIR/basic.pycp|$SCRIPT_DIR/chaining.pycp|$SCRIPT_DIR/types.pycp|$SCRIPT_DIR/clear.pycp|$SCRIPT_DIR/ctor.pycp"
	if cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
		-DWORK_DIR="$REPO_ROOT/build/sstream_equiv" \
		-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" >/dev/null 2>&1; then
		echo "[PASS] AOT 一致性：sstream（shared + static）"
		pass=$((pass + 1))
	else
		echo "[FAIL] AOT 一致性：sstream（重跑并显示差异）"
		cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
			-DWORK_DIR="$REPO_ROOT/build/sstream_equiv" \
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
