#!/usr/bin/env bash
# =====================================================================
# 魔术方法回归：值语义比较 / 身份语义 / Instance 转发 / AST 反射
# 用法：bash tests/magic_methods/run.sh
# =====================================================================
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
[[ -x "$PYCP" ]] || PYCP="$REPO_ROOT/build/pycp.exe"

if [[ ! -x "$PYCP" ]]; then
	echo "ERROR: 找不到可执行文件 $PYCP（请先 cmake --build build）" >&2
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

echo "== 1) 值语义比较 =="
check_ok "String/List/FixedList/Map/Range/None" value_compare.pycp \
	"str_ne True" "str_ne_same False" "str_lt True" "str_le True" \
	"str_gt True" "str_ge True" \
	"list_eq True" "list_ne True" "list_lt True" "list_gt_len True" \
	"list_mul [1, 2, 1, 2]" \
	"fixed_eq True" "fixed_ne True" "fixed_lt True" \
	"map_eq True" "map_ne True" "map_contains True" "map_miss False" \
	"range_eq True" "range_ne True" "range_contains True" "range_miss False" \
	"none_eq True" "none_falsy" "VALUE PASS"

echo "== 2) 身份语义与真值 =="
check_ok "Function/Module/Instance/Iterator" identity_truthiness.pycp \
	"func_eq_self True" "func_ne_other True" \
	"module_eq_self True" "module_ne_other True" \
	"inst_eq_self True" "inst_ne_other True" "inst_truthy True" \
	"inst_hashable 42" "iter_ne True" "iter_truthy True" "IDENTITY PASS"

echo "== 3) Instance 协议转发 =="
check_ok "实例 __call__/__boolean__/__hash__" instance_protocols.pycp \
	"inst_call 3" "inst_bool False" "inst_hash 99" "PROTOCOL PASS"
check_reject "未定义 __call__ 的实例不可调用" err_not_callable.pycp \
	"TypeError" "not callable"

echo "== 4) AST 反射 =="
check_ok "ast.iter_child_nodes / ast.walk" ast_walk.pycp \
	"ast_root Program" "ast_children 1" "ast_walk_positive True" \
	"ast_found_func True" "ast_param_line_positive True" "AST PASS"

echo "==================================="
echo "PASS=$pass  FAIL=$fail"
[[ $fail -eq 0 ]]
