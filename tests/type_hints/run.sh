#!/usr/bin/env bash
# TypeHint 定向测试：VM 行为、AST 元数据与 typehints 库。
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
pass=0; fail=0

check() {
	local name="$1" file="$2" expect="$3"
	local out="$("$PYCP" "$HERE/$file" 2>&1)"
	if [[ "$out" == *"$expect"* ]]; then
		echo "[PASS] $name"; pass=$((pass + 1))
	else
		echo "[FAIL] $name"; echo "$out"; fail=$((fail + 1))
	fi
}

check "变量/参数/返回/成员标注与省略号" basic.pycp "BASIC PASS"
check "字符串类型名不做运行时校验" strings.pycp "STRINGS PASS"
check "typehints 库可引用" library.pycp "LIBRARY PASS"
check "AST 保留 TypeHint 元数据" ast_dump.pycp "<TypeHint: Name int>"
check "AST 保留 Ellipsis 标注" ast_dump.pycp "<TypeHint: Ellipsis ...>"
check "联合 TypeHint 与 None 类型名" union.pycp "UNION PASS"
check "AST 保留 Union 标注" union.pycp "<TypeHint: Union Map | None>"

echo "TYPEHINT RESULT: pass=$pass fail=$fail"
[[ $fail -eq 0 ]]
