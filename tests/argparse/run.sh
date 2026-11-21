#!/usr/bin/env bash
# argparse 标准库回归。
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
pass=0; fail=0

check() {
	local name="$1" script="$2" expect="$3"
	local out="$("$PYCP" "$HERE/$script" 2>&1)"
	if [[ "$out" == *"$expect"* ]]; then
		echo "[PASS] $name"; pass=$((pass + 1))
	else
		echo "[FAIL] $name"; echo "$out"; fail=$((fail + 1))
	fi
}

check "基础参数/默认值/choices/append" basic.pycp "BASIC PASS"
check "可选位置/终止符/count/store_false" defaults.pycp "DEFAULTS PASS"

OUT="$("$PYCP" "$HERE/error.pycp" 2>&1)"
if [[ "$OUT" == *"bad_int True 2"* && "$OUT" == *"unknown True 2"* &&
      "$OUT" == *"missing True 2"* && "$OUT" == *"error: argument"* ]]; then
	echo "[PASS] 错误路径 exit_status=2"; pass=$((pass + 1))
else
	echo "[FAIL] 错误路径"; echo "$OUT"; fail=$((fail + 1))
fi

echo "ARGPARSE RESULT: pass=$pass fail=$fail"
[[ $fail -eq 0 ]]
