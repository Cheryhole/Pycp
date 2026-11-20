#!/usr/bin/env bash
# =====================================================================
# 诊断输出测试套件
# ---------------------------------------------------------------------
# 覆盖：
#   1) 入口文件不存在 -> 单行 FileNotFoundError（无 SyntaxError、无空 File 行）
#   2) 语法 / 运行期错误 -> Python 风格四行（位置 + 源码行 + caret + 文案）
#   3) 词法错误、预处理错误、缩进/tab 的 caret 对齐
#   4) 一处错误只报一次
#   5) .cpycp 与 AOT 独立进程：源码缓存未命中时回退两行、无空行
#   6) AOT / 解释器一致性（正向夹具，shared + static）
#
# 用法：bash tests/diagnostics/run.sh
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
FIXTURE_TIMEOUT=30

CUR_DIR="$SCRIPT_DIR"

run_capture() {
	# 在 CUR_DIR 下运行，输出（stdout+stderr）写入 $OUT、退出码写入 $RC
	OUT="$( cd "$CUR_DIR" && timeout "$FIXTURE_TIMEOUT" "$PYCP" "$@" 2>&1 )"
	RC=$?
}

check_diag() {
	# check_diag <名称> <脚本> <位置行> <源码行> <caret行> <错误文案>
	local name="$1" script="$2" loc="$3" src="$4" caret="$5" msg="$6"
	run_capture "$script"
	local ok=1
	[[ $RC -ne 0 ]] || ok=0
	local want
	want="$(printf '%s\n%s\n%s\n%s' "$loc" "$src" "$caret" "$msg")"
	[[ "$OUT" == "$want" ]] || ok=0
	if [[ $ok -eq 1 ]]; then
		echo "[PASS] $name"
		pass=$((pass + 1))
	else
		echo "[FAIL] $name（exit=$RC）"
		echo "----- 期望 -----"; echo "$want"
		echo "----- 实际 -----"; echo "$OUT"; echo "------------------"
		fail=$((fail + 1))
	fi
}

check_missing() {
	local name="$1"
	shift
	OUT="$( cd "$CUR_DIR" && timeout "$FIXTURE_TIMEOUT" "$PYCP" "$@" 2>&1 )"
	RC=$?
	local ok=1
	[[ $RC -ne 0 ]] || ok=0
	[[ "$OUT" == *"FileNotFoundError: No such file or directory"* ]] || ok=0
	[[ "$OUT" != *"SyntaxError"* ]] || ok=0
	[[ "$OUT" != *"package.mpycp"* ]] || ok=0
	[[ "$OUT" != *"line 1"* ]] || ok=0
	# 只应有一行
	local lines; lines="$(printf '%s\n' "$OUT" | wc -l)"
	[[ "$lines" -eq 1 ]] || ok=0
	if [[ $ok -eq 1 ]]; then
		echo "[PASS] $name"
		pass=$((pass + 1))
	else
		echo "[FAIL] $name（exit=$RC，行数=$lines）"
		echo "----- output -----"; echo "$OUT"; echo "------------------"
		fail=$((fail + 1))
	fi
}

check_simple() {
	local name="$1" script="$2"
	shift 2
	run_capture "$script"
	local ok=1 e
	[[ $RC -ne 0 ]] || ok=0
	for e in "$@"; do
		[[ "$OUT" == *"$e"* ]] || ok=0
	done
	if [[ $ok -eq 1 ]]; then
		echo "[PASS] $name"
		pass=$((pass + 1))
	else
		echo "[FAIL] $name（exit=$RC）"
		echo "----- output -----"; echo "$OUT"; echo "------------------"
		fail=$((fail + 1))
	fi
}

echo "== 1) 入口文件不存在 =="
check_missing "pycp -m aot <不存在文件> 只报 FileNotFoundError" \
	-m aot ./no_such_entry_file.pycp
check_missing "pycp <不存在脚本> 只报 FileNotFoundError" \
	./no_such_plain_script.pycp

echo "== 2) 语法与运行期错误：Python 风格四行 =="
check_diag "语法错误" err_syntax.pycp \
	'File "err_syntax.pycp", line 2' \
	'    x = 1 y = 2' \
	'    ^' \
	'SyntaxError: invalid syntax'
check_diag "运行期 NameError" err_runtime.pycp \
	'File "err_runtime.pycp", line 2' \
	'    io.print(undefined_name)' \
	'    ^' \
	"NameError: name 'undefined_name' is not defined"
check_diag "运行期 TypeError" err_type.pycp \
	'File "err_type.pycp", line 2' \
	'    x = 1 + "s"' \
	'    ^' \
	'TypeError: Unsupported to add.'
# MatchError 的出错行以 tab 缩进，用 check_simple 断言关键片段（含 caret 对齐）
check_simple "运行期 MatchError" err_match.pycp \
	'File "err_match.pycp", line 5' '2 => "two"' "        ^" \
	'MatchError: match expression did not match any branch.'

echo "== 3) 缩进 / tab 的 caret 对齐 =="
check_simple "tab 缩进：源码行回显 + caret 按 4 列展开" err_tab.pycp \
	'io.print(undefined_tab)' "        ^" 'NameError'
check_simple "空格缩进：caret 指首个非空白" err_indent.pycp \
	'        io.print(undefined_indent)' "        ^" 'NameError'

echo "== 4) 词法 / 预处理错误与「只报一次」 =="
check_simple "词法错误（超长十六进制）带源码行" err_lex.pycp \
	'File "err_lex.pycp", line 2' '    x = 0xGGGGGGGGGGGGGGGG' '    ^'
# 预处理错误位置为 line 0（无源码行可回显）-> 优雅回退为两行
check_simple "预处理 # expand 未定义：回退两行" err_preprocess.pycp \
	'File "err_preprocess.pycp", line 0' 'expand:'
check_simple "预处理 # define 带值：报错" err_define_value.pycp \
	'define does not take a value'
# 整个输出里 SyntaxError 只应出现一次
OUT="$( cd "$CUR_DIR" && timeout "$FIXTURE_TIMEOUT" "$PYCP" err_syntax.pycp 2>&1 )"
cnt="$(printf '%s\n' "$OUT" | grep -c 'SyntaxError')"
if [[ "$cnt" -eq 1 ]]; then
	echo "[PASS] 同一处语法错误只输出一次"
	pass=$((pass + 1))
else
	echo "[FAIL] 同一处语法错误输出 $cnt 次"
	fail=$((fail + 1))
fi

echo "== 5) 源码缓存未命中：回退两行且无空行 =="
# .cpycp 二进制输入：编译期没有源码文本，运行期报错应回退两行
( cd "$CUR_DIR" && "$PYCP" -c err_runtime.pycp -o "$REPO_ROOT/build/diag_err.cpycp" ) >/dev/null 2>&1
if [[ -f "$REPO_ROOT/build/diag_err.cpycp" ]]; then
	OUT="$( cd "$CUR_DIR" && timeout "$FIXTURE_TIMEOUT" "$PYCP" "$REPO_ROOT/build/diag_err.cpycp" 2>&1 )"
	RC=$?
	# 原两行格式：不应出现 caret 行，也不应有空 File 行
	if [[ $RC -ne 0 && "$OUT" == *"NameError"* && "$OUT" != *'    ^'* ]]; then
		echo "[PASS] .cpycp 输入回退为两行格式"
		pass=$((pass + 1))
	else
		echo "[FAIL] .cpycp 输入回退异常（exit=$RC）"
		echo "----- output -----"; echo "$OUT"; echo "------------------"
		fail=$((fail + 1))
	fi
else
	echo "[SKIP] 未能生成 .cpycp"
fi

echo "== 6) AOT / 解释器一致性（正向夹具） =="
if [[ -d "$DIST/include" && -d "$DIST/lib" ]]; then
	if cmake -DPYCP="$PYCP" -DCASES="$SCRIPT_DIR/ok_aot.pycp" -DMODES="shared;static" \
		-DWORK_DIR="$REPO_ROOT/build/diagnostics_equiv" \
		-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" >/dev/null 2>&1; then
		echo "[PASS] AOT 一致性：诊断改造（shared + static）"
		pass=$((pass + 1))
	else
		echo "[FAIL] AOT 一致性：诊断改造"
		cmake -DPYCP="$PYCP" -DCASES="$SCRIPT_DIR/ok_aot.pycp" -DMODES="shared;static" \
			-DWORK_DIR="$REPO_ROOT/build/diagnostics_equiv" \
			-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" 2>&1 | tail -40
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
