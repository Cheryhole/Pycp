#!/usr/bin/env bash
# Unified Pycp test suite: one entry point, minimal assertions per documented feature.
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
PYCP="$ROOT/build/pycp"
DIST="$ROOT/build/dist"
CASES="$HERE/cases"
WORK="/tmp/pycp_unified_tests"
pass=0
fail=0

rm -rf "$WORK"
mkdir -p "$WORK"

if [[ ! -x "$PYCP" || ! -d "$DIST/include" ]]; then
	echo "ERROR: 缺少 build/pycp 或 build/dist，请先构建" >&2
	exit 2
fi

ok() { echo "[PASS] $1"; pass=$((pass + 1)); }
bad() { echo "[FAIL] $1"; shift; echo "$@"; fail=$((fail + 1)); }

run_vm() {
	local name="$1" file="$2" marker="$3"
	local out rc
	out="$(cd "$CASES" && timeout 60 "$PYCP" "$file" 2>&1)"; rc=$?
	if [[ $rc -eq 0 && "$out" == *"$marker"* ]]; then ok "$name"
	else bad "$name" "rc=$rc" "$out"; fi
}

echo "== 1) VM: language / operators / objects / stdlib =="
run_vm "语言基础" language.pycp "LANGUAGE PASS"
run_vm "运算符与优先级" operators.pycp "OPERATORS PASS"
run_vm "函数/类/装饰器/TypeHint" objects.pycp "OBJECTS PASS"
run_vm "模块与标准库" modules_stdlib.pycp "MODULES PASS"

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
	-L "$DIST/lib" -lPycpRuntime -Wl,-rpath,"$DIST/lib" \
	-o "$WORK/capi" >"$WORK/capi_build.log" 2>&1; then
	capi_out="$(cd "$WORK" && ./capi 2>&1)"; capi_rc=$?
	if [[ $capi_rc -eq 0 && "$capi_out" == *"CAPI PASS"* ]]; then ok "CAPI"
	else bad "CAPI" "rc=$capi_rc" "$capi_out"; fi
else
	bad "CAPI" "编译失败" "$(cat "$WORK/capi_build.log")"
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
	run_out="$(cd "$out/bld" && ./$name 2>&1)"; rc=$?
	if [[ $rc -eq 0 && "$run_out" == *"$marker"* ]]; then ok "AOT $name 运行"
	else bad "AOT $name 运行" "rc=$rc" "$run_out"; fi
}

echo "== 7) AOT: 生成/构建/运行即可，不比对 VM 输出 =="
if "$PYCP" -m aot --help 2>&1 | grep -Fq "usage: pycp -m aot"; then ok "AOT --help"
else bad "AOT --help" "missing usage"; fi
build_aot "aot_entry.pycp" "$WORK/aot_entry" "aot_entry" "AOT PASS" "--show-imports"
build_aot "project/main.pycp" "$WORK/aot_project" "main" "AOT PROJECT PASS" "--compile-modules=static"

echo ""
echo "RESULT: pass=$pass fail=$fail"
[[ $fail -eq 0 ]]
