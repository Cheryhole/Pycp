#!/usr/bin/env bash
# =====================================================================
# 语法错误输出一致性测试
# ---------------------------------------------------------------------
# 背景：同一处语法错误曾被输出两条（Bison 自动 yyerror 的
#       `SyntaxError: invalid syntax` + 恢复分支手动补充的
#       `unexpected token after statement (missing newline separator)`），
#       且第二条在换行后执行导致行号被抬高 1。
#
# 期望（用户确认：只一条·通用）：同一处语法错误只输出一条
#   `File "<file>", line N` + `SyntaxError: invalid syntax`，N = 出错语句行。
#
# 用法：bash tests/syntax_errors/run.sh
# =====================================================================
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
[[ -x "$PYCP" ]] || PYCP="$REPO_ROOT/build/pycp.exe"

if [[ ! -x "$PYCP" ]]; then
	echo "ERROR: 找不到可执行文件 $PYCP（请先执行 cmake --build build）" >&2
	exit 2
fi

pass=0
fail=0

# 语法错误用例：退出码非 0；`SyntaxError` 出现次数 == expect_count；output 含全部
# 期望片段；且不得再出现旧文案 `unexpected token after statement`。
#   用法：check_errors <名称> <脚本> <期望条数> <期望片段...>
check_errors() {
	local name="$1" script="$2" expect_count="$3"
	shift 3
	local out rc cnt ok=1 e
	out="$(cd "$SCRIPT_DIR" && "$PYCP" "$script" 2>&1)"
	rc=$?
	[[ $rc -ne 0 ]] || ok=0
	cnt="$(printf '%s\n' "$out" | grep -c "SyntaxError")"
	[[ "$cnt" == "$expect_count" ]] || ok=0
	for e in "$@"; do
		[[ "$out" == *"$e"* ]] || ok=0
	done
	[[ "$out" != *"unexpected token after statement"* ]] || ok=0
	if [[ $ok -eq 1 ]]; then
		echo "[PASS] $name"
		pass=$((pass + 1))
	else
		echo "[FAIL] $name（exit=$rc，SyntaxError 计数=$cnt，期望 $expect_count）"
		echo "----- output -----"; echo "$out"; echo "------------------"
		fail=$((fail + 1))
	fi
}

check_errors "语句后多余 token → 恰好一条（line 1）" trailing_token.pycp 1 \
	"line 1" "SyntaxError: invalid syntax"
check_errors "两行独立错误 → 恰好两条（line 1 / line 2）" two_bad_lines.pycp 2 \
	"line 1" "line 2" "SyntaxError: invalid syntax"
check_errors "of 左操作数非标识符 → 恰好一条（line 1）" of_bad_lhs.pycp 1 \
	"line 1" "SyntaxError: invalid syntax"
check_errors "not in 未实现 → 恰好一条（line 1）" not_in.pycp 1 \
	"line 1" "SyntaxError: invalid syntax"
check_errors "repeat N 计数形式已移除 → 恰好一条（line 2）" repeat_count.pycp 1 \
	"line 2" "SyntaxError: invalid syntax"
check_errors "repeat N as i 已移除 → 恰好一条（line 2）" repeat_count_as.pycp 1 \
	"line 2" "SyntaxError: invalid syntax"
check_errors "repeat if 已更名为 loop if → 恰好一条（line 2）" repeat_if.pycp 1 \
	"line 2" "SyntaxError: invalid syntax"

echo "==================================="
echo "PASS=$pass  FAIL=$fail"
if [[ $fail -gt 0 ]]; then
	exit 1
fi
exit 0
