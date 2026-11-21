#!/usr/bin/env bash
# 包角色与包内相对导入回归。
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
pass=0; fail=0

ok() { echo "[PASS] $1"; pass=$((pass+1)); }
bad() { echo "[FAIL] $1"; fail=$((fail+1)); }

# 1) program 包不可 import；错误应是角色拒绝，而不是内部 util 缺失。
OUT="$(cd "$HERE" && timeout 120 "$PYCP" import_program.pycp 2>&1)"; RC=$?
if [[ $RC -ne 0 && "$OUT" == *"declared as a program"* && "$OUT" != *"No module named 'util'"* ]]; then
	ok "as_program 包 import 被拒（非 util 缺失）"
else
	bad "as_program 包 import 行为不符（exit=$RC）"; echo "$OUT"
fi

# 2) -m aot 仍正常。
OUT="$(cd "$HERE" && timeout 60 "$PYCP" -m aot --help 2>&1)"; RC=$?
if [[ $RC -eq 0 && "$OUT" == *"usage: pycp -m aot"* ]]; then
	ok "pycp -m aot 可用"
else
	bad "pycp -m aot --help 失败（exit=$RC）"; echo "$OUT"
fi

# 3) 包内子模块的兄弟导入解析为 pkg.util。
OUT="$(cd "$HERE" && timeout 60 "$PYCP" import_sub.pycp 2>&1)"; RC=$?
if [[ $RC -eq 0 && "$OUT" == *"REL IMPORT PASS"* && "$OUT" == *"rel 49"* ]]; then
	ok "子模块 from util import 解析为兄弟模块"
else
	bad "子模块相对导入失败（exit=$RC）"; echo "$OUT"
fi

echo "ROLE RESULT: pass=$pass fail=$fail"
[[ $fail -eq 0 ]]
