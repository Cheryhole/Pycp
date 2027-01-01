#!/usr/bin/env bash
# Unified Pycp test suite: one entry point, minimal assertions per documented feature.
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
DIST="$ROOT/build/dist"
CASES="$HERE/cases"

case "$(uname -s)" in
	MINGW*|MSYS*|CYGWIN*)
		WINDOWS=1
		EXE_SUFFIX=".exe"
		export CMAKE_GENERATOR="${CMAKE_GENERATOR:-MinGW Makefiles}"
		;;
	*)
		WINDOWS=0
		EXE_SUFFIX=""
		;;
esac
PYCP="$ROOT/build/pycp${EXE_SUFFIX}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/pycp_unified_tests.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
# Windows 通过 PATH 解析 PycpRuntime.dll 与标准库扩展 DLL（无 ELF rpath）。
export PATH="$ROOT/build:$ROOT/build/dist:$ROOT/build/dist/lib:$ROOT/build/backend:$PATH"
# POSIX 用 -Wl,-rpath 固化运行时搜索路径；Windows/PE 不支持该链接器选项。
RPATH_FLAG=""
if [[ $WINDOWS -eq 0 ]]; then RPATH_FLAG="-Wl,-rpath,$DIST/lib"; fi
TIMEOUT_CMD=""
if command -v timeout >/dev/null 2>&1; then TIMEOUT_CMD="timeout 60"; fi

LOG_DIR="${PYCP_TEST_LOG_DIR:-$WORK}"
mkdir -p "$LOG_DIR"
UNIFIED_LOG="$LOG_DIR/unified.log"
: > "$UNIFIED_LOG"
log_line() { printf '%s\n' "$*" >> "$UNIFIED_LOG"; }

pass=0
fail=0

if [[ ! -x "$PYCP" || ! -d "$DIST/include" ]]; then
	echo "ERROR: 缺少 build/pycp${EXE_SUFFIX} 或 build/dist，请先构建" >&2
	log_line "ERROR: 缺少 build/pycp${EXE_SUFFIX} 或 build/dist"
	exit 2
fi

ok() { echo "[PASS] $1"; log_line "[PASS] $1"; pass=$((pass + 1)); }
bad() {
	local label="$1"
	shift
	echo "[FAIL] $label"
	echo "$@"
	log_line "[FAIL] $label" "$@"
	fail=$((fail + 1))
}

run_vm() {
	local name="$1" file="$2" marker="$3"
	local out rc
	out="$(cd "$CASES" && $TIMEOUT_CMD "$PYCP" "$file" 2>&1)"; rc=$?
	log_line "--- $name (rc=$rc) ---" "$out"
	if [[ $rc -eq 0 && "$out" == *"$marker"* ]]; then ok "$name"
	else bad "$name" "rc=$rc" "$out"; fi
}

echo "== 1) VM: language / operators / objects / stdlib =="
run_vm "语言基础" language.pycp "LANGUAGE PASS"
run_vm "match / case 统一语法" match_case.pycp "MATCH CASE PASS"
run_vm "loop 表达式值语义" loop_value.pycp "LOOP VALUE PASS"
run_vm "f-string 插值" fstring.pycp "FSTRING PASS"
run_vm "FixedList 字面量" fixedlist.pycp "FIXEDLIST PASS"
run_vm "容器字面量" container_literals.pycp "CONTAINER LITERALS PASS"
run_vm "预处理器与 # 前缀" preproc_hash.pycp "PREPROC HASH PASS"
run_vm "Python 风格链式比较" comparison_chain.pycp "COMPARISON CHAIN PASS"
run_vm "catch 完整路径类身份匹配" catch_path.pycp "CATCH PATH PASS"
run_vm "pycp 作用域与 eval/exec" pycp_scope.pycp "SCOPE PASS"
run_vm "字符串 NUL 与字节语义" string_nul.pycp "STRING NUL PASS"
run_vm "Integer/Float 严格解析" integer_parse.pycp "INTEGER PARSE PASS"
run_vm "VM 异常安全" exception_safety.pycp "EXCEPTION SAFETY PASS"
run_vm "数值语义（跨类型/精确比较/溢出/位移）" numeric_semantics.pycp "NUMERIC SEMANTICS PASS"
run_vm "Map 视图方法" map_view.pycp "MAP VIEW PASS"
run_vm "GC 生命周期（脚本侧）" gc_lifecycle.pycp "GC LIFECYCLE PASS"
run_vm "相等语义（EQ-001~EQ-006）" equality_semantics.pycp "EQUALITY SEMANTICS PASS"
run_vm "运算符与优先级" operators.pycp "OPERATORS PASS"
run_vm "函数/类/装饰器/TypeHint" objects.pycp "OBJECTS PASS"
run_vm "模块与标准库" modules_stdlib.pycp "MODULES PASS"
run_vm "循环导入" circular_import.pycp "CIRCULAR IMPORT PASS"
run_vm "import 顺序" import_order.pycp "IMPORT ORDER PASS"
run_vm "导入遮蔽与重绑定" shadow_import.pycp "SHADOW IMPORT PASS"
run_vm "模块初始化失败回滚" init_failure.pycp "INIT FAILURE ROLLBACK PASS"
run_vm "异常处理" exceptions.pycp "EXCEPTIONS PASS"
run_vm "异常 typeof" exception_typeof.pycp "EXCEPTION TYPEOF PASS"
run_vm "执行帧 RAII" frame_raii.pycp "FRAME RAII PASS"
run_vm "异常继承链匹配" exception_inheritance.pycp "EXCEPTION INHERITANCE PASS"
run_vm "time 标准库" time_stdlib.pycp "TIME PASS"
run_vm "os.run 超时" os_timeout.pycp "OS TIMEOUT PASS"
run_vm "跨平台系统集成" platform_integration.pycp "PLATFORM INTEGRATION PASS"
run_vm "裸 return" bare_return.pycp "BARE RETURN PASS"
run_vm "多行回调实参" multiline_callback.pycp "CALLBACK PASS"
run_vm "AOT 函数名与闭包" aot_issue_fixes.pycp "AOT ISSUES PASS"
run_vm "AOT 模块状态（顶层赋值/类）" aot_module_state.pycp "MODULE STATE PASS"
run_vm "包子模块导入" aot_pkg/main.pycp "AOT PKG PASS"

echo "== 2) Preprocessor =="
pp_out="$WORK/preprocessed.pycp"
if "$PYCP" -p "$CASES/preprocessor.pycp" -o "$pp_out" >"$WORK/pp.log" 2>&1 &&
   grep -Fq '# 100 "virtual.pycp"' "$pp_out" &&
   grep -Fq 'Pycp' "$pp_out"; then
	ok "预处理指令"
else
	bad "预处理指令" "$(cat "$WORK/pp.log" 2>/dev/null)"
fi

echo "== 3) Diagnostics =="
diag_out="$("$PYCP" "$CASES/diagnostics_bad.pycp" 2>&1)"; diag_rc=$?
if [[ $diag_rc -ne 0 && "$diag_out" == *"File"* && "$diag_out" == *"SyntaxError"* ]]; then
	ok "诊断格式"
else
	bad "诊断格式" "rc=$diag_rc" "$diag_out"
fi

# `let` 是唯一声明形式：未声明即赋值必须抛 NameError。
und_out="$("$PYCP" "$CASES/undeclared_assign.pycp" 2>&1)"; und_rc=$?
if [[ $und_rc -ne 0 && "$und_out" == *"NameError"* && "$und_out" == *"'y' is not defined"* ]]; then
	ok "未声明赋值抛 NameError"
else
	bad "未声明赋值抛 NameError" "rc=$und_rc" "$und_out"
fi

# 未捕获异常：Python 风格回溯（最外层在前），退出码非 0。
unc_out="$("$PYCP" "$CASES/exceptions_uncaught.pycp" 2>&1)"; unc_rc=$?
if [[ $unc_rc -ne 0 && "$unc_out" == *"Traceback (most recent call last):"* &&
      "$unc_out" == *"in inner"* && "$unc_out" == *"ValueError: deep"* ]]; then
	ok "未捕获异常回溯"
else
	bad "未捕获异常回溯" "rc=$unc_rc" "$unc_out"
fi

# try! expr：打印回溯后以退出码 1 终止，且不被外层 catch 捕获。
fat_out="$("$PYCP" "$CASES/exceptions_fatal.pycp" 2>&1)"; fat_rc=$?
if [[ $fat_rc -eq 1 && "$fat_out" == *"Traceback (most recent call last):"* &&
      "$fat_out" == *"ValueError: fatal boom"* && "$fat_out" != *"MUST NOT PRINT"* ]]; then
	ok "try! 打印回溯并终止"
else
	bad "try! 打印回溯并终止" "rc=$fat_rc" "$fat_out"
fi

# 容器字面量与参数组合的编译期诊断（负例写入 $WORK，避免被 AOT 等价性 glob 收集）。
# id 仅含 ASCII 安全字符，用于临时文件名；name 是输出中的可读名称。
diag_case() {
	local id="$1" name="$2" code="$3" expected="$4"
	local f="$WORK/diag_${id}.pycp"
	printf '%s\n' "$code" > "$f"
	local out rc
	out="$("$PYCP" "$f" 2>&1)"; rc=$?
	if [[ $rc -ne 0 && "$out" == *"$expected"* ]]; then ok "诊断：$name"
	else bad "诊断：$name" "rc=$rc" "$out"; fi
}
diag_case "bare_hash" "裸 #" 'let x = #' "'#' must be followed by"
diag_case "fixedlist_unclosed" "FixedList 未闭合" 'let x = #[1, 2' 'SyntaxError'
diag_case "map_unclosed" "Map 未闭合" 'let x = #{"a": 1' 'SyntaxError'
diag_case "args_default" "*args 默认值" 'func f(*args: List = 10) {}' '*args cannot have a default value'
diag_case "kwargs_default" "**kwargs 默认值" 'func g(**kwargs: Map = #{}) {}' '**kwargs cannot have a default value'
diag_case "bare_star_empty" "裸 * 后无 keyword-only" 'func h(*, **kwargs) {}' 'named arguments must follow bare *'
diag_case "import_diag_path" "导入诊断路径" 'import nonexistent_pkg_mod' './nonexistent_pkg_mod.pycp or ./nonexistent_pkg_mod.cpycp'

# match / case 语法诊断：位置与具体原因（负例写入 $WORK，避免被 AOT 等价性 glob 收集）。
match_mixed_src='match 1 {
    case 1 {
        io.print("one")
    }
    case 2 => 200
}'
match_default_src='match 1 {
    case x {
        io.print(x)
    }
    case 1 {
        io.print("one")
    }
}'
diag_case "match_no_case" "match 缺 case" 'match 1 { 1 => 100 }' 'KW_CASE'
diag_case "match_no_pattern" "match 缺模式" 'match 1 { case => 100 }' 'SyntaxError'
diag_case "match_no_body" "match 缺分支体" 'match 1 { case 1 }' 'unexpected OP_RBRACE'
diag_case "match_no_rhs" "match 缺 => 表达式" 'match 1 { case 1 => }' 'SyntaxError'
diag_case "match_bad_or" "match 非法多候选值" 'match 1 { case 1 or => 100 }' 'SyntaxError'
diag_case "match_mixed" "match 混合语句/表达式模式" "$match_mixed_src" 'cannot mix statement and expression branches'
diag_case "match_default_mid" "match 默认分支非末尾" "$match_default_src" 'default binding branch must be the last'

# 同一负例在 -m aot 前端（共享 Parser）也必须报相同错误。
diag_match_aot() {
	local id="$1" name="$2" code="$3" expected="$4"
	local f="$WORK/diag_${id}.pycp"
	printf '%s\n' "$code" > "$f"
	local out rc
	out="$("$PYCP" -m aot "$f" "$WORK/diag_${id}_aot" 2>&1)"; rc=$?
	if [[ $rc -ne 0 && "$out" == *"$expected"* ]]; then ok "AOT 前端诊断：$name"
	else bad "AOT 前端诊断：$name" "rc=$rc" "$out"; fi
}
diag_match_aot "match_mixed" "match 混合语句/表达式模式" "$match_mixed_src" 'cannot mix statement and expression branches'
diag_match_aot "match_default_mid" "match 默认分支非末尾" "$match_default_src" 'default binding branch must be the last'

# 裸 throw 在 catch 之外：编译期错误。
bt_out="$("$PYCP" "$CASES/exceptions_bad_throw.pycp" 2>&1)"; bt_rc=$?
if [[ $bt_rc -ne 0 && "$bt_out" == *"bare 'throw'"* ]]; then
	ok "裸 throw 仅限 catch 内"
else
	bad "裸 throw 仅限 catch 内" "rc=$bt_rc" "$bt_out"
fi

# `break <value>` 仅 loop { } 允许：解释器在编译期报错，AOT 在生成期报同样的错。
# 负例写入 $WORK（不放进 tests/，避免被 pycp-aot-equiv 的 glob 收集成 SKIP）。
bad_lv="$WORK/bad_break_value.pycp"
cat >"$bad_lv" <<'EOF'
let c = True
loop if c {
    break 1
}
EOF
lv_out="$("$PYCP" "$bad_lv" 2>&1)"; lv_rc=$?
if [[ $lv_rc -ne 0 && "$lv_out" == *"break with a value is only allowed"* ]]; then
	ok "break 带值仅限 loop { }（解释器）"
else
	bad "break 带值仅限 loop { }（解释器）" "rc=$lv_rc" "$lv_out"
fi

lv_aot_out="$("$PYCP" -m aot "$bad_lv" "$WORK/bad_break_value_aot" 2>&1)"; lv_aot_rc=$?
# AOT 生成前会经 bytecode.load_set 完整编译一遍，故 codegen 的编译期校验同样生效。
if [[ $lv_aot_rc -ne 0 && "$lv_aot_out" == *"break with a value is only allowed"* ]]; then
	ok "break 带值仅限 loop { }（AOT）"
else
	bad "break 带值仅限 loop { }（AOT）" "rc=$lv_aot_rc" "$lv_aot_out"
fi

# f-string 诊断：首版限制都在编译期报 SyntaxError（词法/语法层），逐条断言文案。
# 负例写入 $WORK，不放进 tests/（避免被 pycp-aot-equiv 的 glob 收集成 SKIP）。
fstr_case() {
	local name="$1" src="$2" expect="$3"
	printf '%s\n' "$src" >"$WORK/fstr_bad.pycp"
	local out rc
	out="$("$PYCP" "$WORK/fstr_bad.pycp" 2>&1)"; rc=$?
	if [[ $rc -ne 0 && "$out" == *"$expect"* ]]; then ok "f-string 诊断：$name"
	else bad "f-string 诊断：$name" "rc=$rc" "$out"; fi
}
fstr_case "未闭合插值" 'io.print(f"{1")' "unterminated f-string interpolation."
fstr_case "空插值" 'io.print(f"{}")' "empty expression in f-string interpolation."
fstr_case "转换后缀" 'let a = 1
io.print(f"{a!s}")' "conversion specifiers (!s / !r) are not supported"
fstr_case "格式说明符" 'let a = 1
io.print(f"{a:d}")' "format specifiers are not supported"
fstr_case "单右花括号" 'io.print(f"}")' "single '}' in f-string"
fstr_case "嵌套 f-string" 'io.print(f"{f"x"}")' "nested f-strings are not supported."
fstr_case "跨行" 'io.print(f"a
b")' "f-string literals must be single-line."
fstr_case "块表达式插值" 'io.print(f"{loop { break 1 }}")' "block expressions"

echo "== 4) REPL =="
repl_out="$("$PYCP" <"$CASES/repl_input.txt" 2>&1)"; repl_rc=$?
if [[ $repl_rc -eq 0 && "$repl_out" == *"REPL PASS"* ]]; then ok "REPL"
else bad "REPL" "rc=$repl_rc" "$repl_out"; fi

echo "== 5) Bytecode compile/run =="
if "$PYCP" -c "$CASES/language.pycp" -o "$WORK/language.cpycp" >"$WORK/bytecode.log" 2>&1 &&
   "$PYCP" "$WORK/language.cpycp" 2>&1 | grep -Fq "LANGUAGE PASS"; then
	ok "字节码编译与执行"
else
	bad "字节码编译与执行" "$(cat "$WORK/bytecode.log" 2>/dev/null)"
fi

echo "== 6) CAPI =="
if gcc -std=c11 -Wall -Wextra \
	-I "$DIST/include" "$CASES/capi.c" \
	-L "$DIST/lib" -lPycpRuntime $RPATH_FLAG \
	-o "$WORK/capi${EXE_SUFFIX}" >"$WORK/capi_build.log" 2>&1; then
	capi_out="$(cd "$WORK" && ./capi${EXE_SUFFIX} 2>&1)"; capi_rc=$?
	if [[ $capi_rc -eq 0 && "$capi_out" == *"CAPI PASS"* ]]; then ok "CAPI"
	else bad "CAPI" "rc=$capi_rc" "$capi_out"; fi
else
	bad "CAPI" "编译失败" "$(cat "$WORK/capi_build.log")"
fi

echo "== 6b) C++ interop handles =="
if c++ -std=c++17 -I "$ROOT/src" "$ROOT/src/abi/PycpInteropSelfTest.cpp" \
	-L "$DIST/lib" -lPycpRuntime $RPATH_FLAG \
	-o "$WORK/interop${EXE_SUFFIX}" >"$WORK/interop_build.log" 2>&1; then
	interop_out="$("$WORK/interop"${EXE_SUFFIX} 2>&1)"; interop_rc=$?
	if [[ $interop_rc -eq 0 && "$interop_out" == *"INTEROP OK"* ]]; then ok "C++ 互操作句柄"
	else bad "C++ 互操作句柄" "rc=$interop_rc" "$interop_out"; fi
else
	bad "C++ 互操作句柄" "编译失败" "$(cat "$WORK/interop_build.log")"
fi

echo "== 6b) GC / ownership selftest (C++) =="
if c++ -std=c++17 -Wall -Wextra \
	-I "$DIST/include" "$CASES/gc_selftest.cpp" \
	-L "$DIST/lib" -lPycpRuntime $RPATH_FLAG \
	-o "$WORK/gc_selftest${EXE_SUFFIX}" >"$WORK/gc_build.log" 2>&1; then
	gc_out="$("$WORK/gc_selftest"${EXE_SUFFIX} 2>&1)"; gc_rc=$?
	if [[ $gc_rc -eq 0 && "$gc_out" == *"GC SELFTEST PASS"* ]]; then ok "GC / 所有权自测"
	else bad "GC / 所有权自测" "rc=$gc_rc" "$gc_out"; fi
else
	bad "GC / 所有权自测" "编译失败" "$(cat "$WORK/gc_build.log")"
fi

echo "== 6c) Bytecode / parser selftest (C++) =="
if c++ -std=c++17 -Wall -Wextra \
	-I "$DIST/include" "$CASES/bytecode_selftest.cpp" \
	-L "$DIST/lib" -lPycpRuntime $RPATH_FLAG \
	-o "$WORK/bytecode_selftest${EXE_SUFFIX}" >"$WORK/bc_build.log" 2>&1; then
	bc_out="$("$WORK/bytecode_selftest"${EXE_SUFFIX} 2>&1)"; bc_rc=$?
	if [[ $bc_rc -eq 0 && "$bc_out" == *"BYTECODE SELFTEST PASS"* ]]; then ok "字节码/解析自测"
	else bad "字节码/解析自测" "rc=$bc_rc" "$bc_out"; fi
else
	bad "字节码/解析自测" "编译失败" "$(cat "$WORK/bc_build.log")"
fi

echo "== 6d) Equality semantics selftest (C++) =="
if c++ -std=c++17 -Wall -Wextra \
	-I "$DIST/include" "$CASES/equality_selftest.cpp" \
	-L "$DIST/lib" -lPycpRuntime $RPATH_FLAG \
	-o "$WORK/equality_selftest${EXE_SUFFIX}" >"$WORK/eq_build.log" 2>&1; then
	eq_out="$("$WORK/equality_selftest"${EXE_SUFFIX} 2>&1)"; eq_rc=$?
	if [[ $eq_rc -eq 0 && "$eq_out" == *"EQUALITY SELFTEST PASS"* ]]; then ok "相等语义自测"
	else bad "相等语义自测" "rc=$eq_rc" "$eq_out"; fi
else
	bad "相等语义自测" "编译失败" "$(cat "$WORK/eq_build.log")"
fi

echo "== 6e) Import cache selftest (C++) =="
if c++ -std=c++17 -Wall -Wextra \
	-I "$ROOT/src" "$CASES/import_cache_selftest.cpp" \
	-L "$DIST/lib" -lPycpRuntime $RPATH_FLAG \
	-o "$WORK/import_cache_selftest${EXE_SUFFIX}" >"$WORK/import_cache_build.log" 2>&1; then
	ic_out="$("$WORK/import_cache_selftest"${EXE_SUFFIX} 2>&1)"; ic_rc=$?
	if [[ $ic_rc -eq 0 && "$ic_out" == *"IMPORT CACHE SELFTEST PASS"* ]]; then ok "进程级导入缓存自测"
	else bad "进程级导入缓存自测" "rc=$ic_rc" "$ic_out"; fi
else
	bad "进程级导入缓存自测" "编译失败" "$(cat "$WORK/import_cache_build.log")"
fi

echo "== 6e-2) Dynamic import: .cpycp module =="
cp_mod="$WORK/cpycp_mod"
mkdir -p "$cp_mod"
printf 'let value = 41\n' > "$cp_mod/bytevalue.pycp"
if "$PYCP" -c "$cp_mod/bytevalue.pycp" -o "$cp_mod/bytevalue.cpycp" >"$WORK/cpycp_compile.log" 2>&1; then
	rm -f "$cp_mod/bytevalue.pycp"
	printf 'import io\nimport bytevalue\nio.print(bytevalue.value)\n' > "$cp_mod/main.pycp"
	cp_out="$(cd "$cp_mod" && "$PYCP" main.pycp 2>&1)"; cp_rc=$?
	if [[ $cp_rc -eq 0 && "$cp_out" == "41" ]]; then ok "动态导入 .cpycp 模块"
	else bad "动态导入 .cpycp 模块" "rc=$cp_rc" "$cp_out"; fi
else
	bad "动态导入 .cpycp 模块" "编译失败" "$(cat "$WORK/cpycp_compile.log")"
fi

echo "== 6e-3) Dynamic import: invalid native library fails without caching =="
badmod_dir="$WORK/badmod"
mkdir -p "$badmod_dir"
io_lib="$(ls "$DIST"/stdlib/io.so "$DIST"/stdlib/io.dylib "$DIST"/stdlib/io.dll 2>/dev/null | head -n 1)"
if [[ -n "$io_lib" ]]; then
	io_ext="${io_lib##*.}"
	cp "$io_lib" "$badmod_dir/badmod.$io_ext"
	printf 'import badmod\n' > "$badmod_dir/main.pycp"
	bm_out="$(cd "$badmod_dir" && "$PYCP" main.pycp 2>&1)"; bm_rc=$?
	if [[ $bm_rc -ne 0 && "$bm_out" == *"has no entry symbol"* ]]; then
		ok "动态库缺少入口符号时报错"
	else
		bad "动态库缺少入口符号时报错" "rc=$bm_rc" "$bm_out"
	fi
else
	bad "动态库缺少入口符号时报错" "未找到 stdlib/io 动态库"
fi

echo "== 6f) Install env script (POSIX escaping / dedup) =="
if [[ $WINDOWS -eq 1 ]]; then
	echo "[SKIP] 安装环境脚本转义与去重（Windows 走 PowerShell 分支）"
else
env_work="$WORK/install_env"
env_home="$env_work/home"
env_prefix="$env_work/a\"b\$c\`d"
rm -rf "$env_work" && mkdir -p "$env_home"
env_ok=True
for run in 1 2; do
	HOME="$env_home" SHELL=/bin/zsh cmake -DPYCP_INSTALL_ENV=ON \
		-DCMAKE_INSTALL_PREFIX="$env_prefix" -P "$ROOT/cmake/PycpInstallEnv.cmake" \
		>"$WORK/install_env.log" 2>&1 || env_ok=False
done
if [[ $env_ok == True ]] && zsh -n "$env_home/.zshrc" &&
   [[ $(grep -Fc 'export PYCP_HOME=' "$env_home/.zshrc") -eq 1 ]] &&
   [[ $(grep -Fc 'export PATH=' "$env_home/.zshrc") -eq 1 ]]; then
	ok "安装环境脚本转义与去重"
else
	bad "安装环境脚本转义与去重" "$(cat "$env_home/.zshrc" 2>/dev/null)" "$(cat "$WORK/install_env.log" 2>/dev/null)"
fi
fi

echo "== 6) Package roles =="
pkg_dir="$CASES/packages"
lib_out="$(cd "$pkg_dir" && "$PYCP" "$CASES/import_lib.pycp" 2>&1)"; lib_rc=$?
if [[ $lib_rc -eq 0 && "$lib_out" != *"Error"* ]]; then ok "library 包可 import"
else bad "library 包可 import" "rc=$lib_rc" "$lib_out"; fi

prog_out="$(cd "$pkg_dir" && "$PYCP" "$CASES/import_prog.pycp" 2>&1)"; prog_rc=$?
if [[ $prog_rc -ne 0 && "$prog_out" == *"declared as a program"* ]]; then ok "program 包拒绝 import"
else bad "program 包拒绝 import" "rc=$prog_rc" "$prog_out"; fi

mlib_out="$(cd "$pkg_dir" && "$PYCP" -m lib_pkg 2>&1)"; mlib_rc=$?
if [[ $mlib_rc -ne 0 && "$mlib_out" == *"cannot be run as a program"* ]]; then ok "library 包拒绝 -m"
else bad "library 包拒绝 -m" "rc=$mlib_rc" "$mlib_out"; fi

build_aot() {
	local entry="$1" out="$2" name="$3" marker="$4"
	local extra="${5:-}"
	if ! (cd "$CASES" && "$PYCP" -m aot "$entry" "$out" $extra >"$WORK/${name}_aot.log" 2>&1); then
		bad "AOT $name 生成" "$(cat "$WORK/${name}_aot.log")"; return
	fi
	if ! cmake -S "$out" -B "$out/bld" -DPYCP_DIST="$DIST" >"$WORK/${name}_cfg.log" 2>&1 ||
	   ! cmake --build "$out/bld" -j8 >"$WORK/${name}_build.log" 2>&1; then
		bad "AOT $name 构建" "$(cat "$WORK/${name}_build.log" 2>/dev/null)"; return
	fi
	local run_out rc
	run_out="$(cd "$out/bld" && "./$name${EXE_SUFFIX}" 2>&1)"; rc=$?
	if [[ $rc -eq 0 && "$run_out" == *"$marker"* ]]; then ok "AOT $name 运行"
	else bad "AOT $name 运行" "rc=$rc" "$run_out"; fi
}

build_aot_expect_fail() {
	local entry="$1" out="$2" name="$3" expected="$4"
	local extra="${5:-}"
	if ! (cd "$CASES" && "$PYCP" -m aot "$entry" "$out" $extra >"$WORK/${name}_aot.log" 2>&1); then
		bad "AOT $name 生成" "$(cat "$WORK/${name}_aot.log")"; return
	fi
	if ! cmake -S "$out" -B "$out/bld" -DPYCP_DIST="$DIST" >"$WORK/${name}_cfg.log" 2>&1 ||
	   ! cmake --build "$out/bld" -j8 >"$WORK/${name}_build.log" 2>&1; then
		bad "AOT $name 构建" "$(cat "$WORK/${name}_build.log" 2>/dev/null)"; return
	fi
	local run_out rc
	run_out="$(cd "$out/bld" && "./$name${EXE_SUFFIX}" 2>&1)"; rc=$?
	if [[ $rc -ne 0 && "$run_out" == *"$expected"* ]]; then ok "AOT $name 运行（预期失败：未声明赋值）"
	else bad "AOT $name 运行（预期失败）" "rc=$rc" "$run_out"; fi
}

build_aot_compile_fail() {
	local entry="$1" name="$2" expected="$3"
	local out="$WORK/aot_cfail_$name"
	local gen_out
	gen_out="$(cd "$CASES" && "$PYCP" -m aot "$entry" "$out" 2>&1)"; local rc=$?
	if [[ $rc -ne 0 && "$gen_out" == *"$expected"* ]]; then
		ok "AOT ${name} 编译期拒绝 (${expected})"
	else
		bad "AOT $name 编译期拒绝" "rc=$rc" "$gen_out"
	fi
}

build_aot_diag() {
	local mode="$1" out="$2" name="$3"
	if ! (cd "$CASES" && "$PYCP" -m aot aot_error.pycp "$out" --mode="$mode" >"$WORK/${name}_aot.log" 2>&1); then
		bad "AOT $name 生成" "$(cat "$WORK/${name}_aot.log")"; return
	fi
	if ! cmake -S "$out" -B "$out/bld" -DPYCP_DIST="$DIST" >"$WORK/${name}_cfg.log" 2>&1 ||
	   ! cmake --build "$out/bld" -j8 >"$WORK/${name}_build.log" 2>&1; then
		bad "AOT $name 构建" "$(cat "$WORK/${name}_build.log" 2>/dev/null)"; return
	fi
	local err rc
	err="$(cd "$out/bld" && "./$name${EXE_SUFFIX}" 2>&1 >/dev/null)"; rc=$?
	if [[ $mode == "release" ]]; then
		if [[ $rc -eq 1 && "$err" == *"ValueError: bad input"* &&
		      "$err" != *"Traceback"* && "$err" != *"File \""* && "$err" != *"line"* ]]; then
			ok "AOT release 诊断：类型 + 消息"
		else
			bad "AOT release 诊断：类型 + 消息" "rc=$rc $err"
		fi
	else
		if [[ $rc -eq 1 && "$err" == *"Traceback (most recent call last):"* &&
		      "$err" == *"File"* && "$err" == *"line"* && "$err" == *"ValueError: bad input"* ]]; then
			ok "AOT debug 诊断：完整回溯"
		else
			bad "AOT debug 诊断：完整回溯" "rc=$rc $err"
		fi
	fi
}

echo "== 7) AOT: 生成/构建/运行即可，不比对 VM 输出 =="
if "$PYCP" -m aot --help 2>&1 | grep -Fq "usage: pycp -m aot" &&
   "$PYCP" -m aot --help 2>&1 | grep -Fq -- "--mode"; then ok "AOT --help"
else bad "AOT --help" "missing usage or --mode"; fi
build_aot "aot_entry.pycp" "$WORK/aot_entry" "aot_entry" "AOT PASS" "--show-imports"
# stats.pycp 的裸赋值 `s = 0` 未声明：解释器与 AOT 都必须以 NameError 失败。
build_aot_expect_fail "project/main.pycp" "$WORK/aot_project" "main" "name 's' is not defined" "--compile-modules=static"
build_aot "aot_exceptions.pycp" "$WORK/aot_exceptions" "aot_exceptions" "AOT EXCEPTIONS PASS"
build_aot "exception_inheritance.pycp" "$WORK/aot_exception_inheritance" "exception_inheritance" "EXCEPTION INHERITANCE PASS"
build_aot "exception_typeof.pycp" "$WORK/aot_exception_typeof" "exception_typeof" "EXCEPTION TYPEOF PASS" "--compile-modules=static"
build_aot "aot_issue_fixes.pycp" "$WORK/aot_issue_fixes" "aot_issue_fixes" "AOT ISSUES PASS"
build_aot "aot_module_state.pycp" "$WORK/aot_module_state" "aot_module_state" "MODULE STATE PASS"
build_aot "objects.pycp" "$WORK/aot_objects" "objects" "OBJECTS PASS"
build_aot "aot_pkg/main.pycp" "$WORK/aot_pkg" "main" "AOT PKG PASS"
build_aot "circular_import.pycp" "$WORK/aot_circular" "circular_import" "CIRCULAR IMPORT PASS"
build_aot "import_order.pycp" "$WORK/aot_order" "import_order" "IMPORT ORDER PASS"
build_aot "shadow_import.pycp" "$WORK/aot_shadow" "shadow_import" "SHADOW IMPORT PASS"
build_aot "container_literals.pycp" "$WORK/aot_container_literals" "container_literals" "CONTAINER LITERALS PASS"
build_aot "match_case.pycp" "$WORK/aot_match_case" "match_case" "MATCH CASE PASS"
build_aot "comparison_chain.pycp" "$WORK/aot_comparison_chain" "comparison_chain" "COMPARISON CHAIN PASS"
build_aot "catch_path.pycp" "$WORK/aot_catch_path" "catch_path" "CATCH PATH PASS"
build_aot "aot_rebind_from_import.pycp" "$WORK/aot_rebind" "aot_rebind_from_import" "fake"
if grep -Fq "PycpModule_aot_rebind_from_import_Reset" "$WORK/aot_rebind/__pycp_main.gen.cpp"; then
	ok "AOT 生成模块包含 Reset 入口"
else
	bad "AOT 生成模块包含 Reset 入口" "$(grep -n '_Reset' "$WORK/aot_rebind/__pycp_main.gen.cpp" 2>/dev/null)"
fi
# 静态翻译模块必须直接引用初始化符号并经 InitStaticModule 初始化，
# 不得在运行时通过 ImportModule 查找/加载静态模块。
build_aot "aot_rebind_from_import.pycp" "$WORK/aot_rebind_static" "aot_rebind_from_import" "fake" "--compile-modules=static"
if grep -Fq 'Pycp::InitStaticModule("aot_rebind_helper", &PycpModule_aot_rebind_helper)' \
   "$WORK/aot_rebind_static/__pycp_main.gen.cpp" &&
   ! grep -Fq 'ImportModule("aot_rebind_helper")' "$WORK/aot_rebind_static/__pycp_main.gen.cpp"; then
	ok "AOT 静态模块直接初始化调用"
else
	bad "AOT 静态模块直接初始化调用" \
	    "$(grep -n 'aot_rebind_helper' "$WORK/aot_rebind_static/__pycp_main.gen.cpp" 2>/dev/null)"
fi
# 静态模块循环导入：不再因静态库循环链接失败，且初始化占位语义与 VM 一致。
build_aot "circular_import.pycp" "$WORK/aot_circular_static" "circular_import" \
	"CIRCULAR IMPORT PASS" "--compile-modules=static"
build_aot_compile_fail "aot_bad_import_in_func.pycp" "bad_import_in_func" "AOT unsupported"
build_aot_compile_fail "aot_bad_delete.pycp" "bad_delete" "AOT unsupported"
build_aot_diag "release" "$WORK/aot_error_release" "aot_error"
build_aot_diag "debug" "$WORK/aot_error_debug" "aot_error"

# 包清单声明 debug；CLI --mode=release 覆盖清单声明，默认仍为 release。
build_aot "aot_mode_pkg" "$WORK/aot_mode_pkg" "aot_mode_pkg" "AOT MODE PASS"
build_aot "aot_mode_pkg" "$WORK/aot_mode_pkg_release" "aot_mode_pkg" "AOT MODE PASS" "--mode=release"
if grep -Fq "# AOT mode     : debug" "$WORK/aot_mode_pkg/CMakeLists.txt" &&
   grep -Fq "# AOT mode     : release" "$WORK/aot_mode_pkg_release/CMakeLists.txt"; then
	ok "AOT 模式：包清单 debug + CLI release 覆盖"
else
	bad "AOT 模式：包清单 debug + CLI release 覆盖" \
	    "$(grep 'AOT mode' "$WORK/aot_mode_pkg/CMakeLists.txt" "$WORK/aot_mode_pkg_release/CMakeLists.txt" 2>/dev/null)"
fi

echo "== 8) AOT 等价性调度脚本：JOBS=1/2/4 串行与并行路径 =="
for jobs in 1 2 4; do
	# Windows 下显式转成 D:/... 原生路径，避免 CMake -D 解析反斜杠及 worker .cmd 路径歧义。
	equiv_pycp="$PYCP"
	equiv_cases="$CASES/language.pycp|$CASES/loop_value.pycp"
	equiv_work="$WORK/equiv_smoke_$jobs"
	equiv_script="$ROOT/cmake/PycpAotEquivalence.cmake"
	if [[ $WINDOWS -eq 1 ]]; then
		equiv_pycp="$(cygpath -m "$PYCP")"
		equiv_cases="$(cygpath -m "$CASES/language.pycp")|$(cygpath -m "$CASES/loop_value.pycp")"
		equiv_work="$(cygpath -m "$WORK/equiv_smoke_$jobs")"
		equiv_script="$(cygpath -m "$ROOT/cmake/PycpAotEquivalence.cmake")"
	fi
	equiv_out="$($TIMEOUT_CMD cmake \
		-DPYCP="$equiv_pycp" \
		-DCASES="$equiv_cases" \
		-DMODES="shared|static" \
		-DWORK_DIR="$equiv_work" \
		-DAOT_MODE=debug \
		-DJOBS="$jobs" \
		-P "$equiv_script" 2>&1)"; equiv_rc=$?
	if [[ $equiv_rc -eq 0 && "$equiv_out" == *"Total           : 4"* &&
	      "$equiv_out" == *"Passed          : 4"* &&
	      "$equiv_out" == *"Failed          : 0 (generate=0, build=0, mismatch=0, worker=0)"* ]]; then
		ok "等价性调度 JOBS=$jobs"
	else
		bad "等价性调度 JOBS=$jobs" "rc=$equiv_rc" "$equiv_out"
	fi
done

echo ""
echo "RESULT: pass=$pass fail=$fail"
log_line "RESULT: pass=$pass fail=$fail"
[[ $fail -eq 0 ]]
