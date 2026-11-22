#!/usr/bin/env bash
# =====================================================================
# AOT 回归套件（AST 结构化生成器）
# ---------------------------------------------------------------------
# 1) VM 与 `pycp -m aot` 产物逐字节对比 stdout+stderr+退出码。
# 2) 核心场景：表达式、控制流、函数/闭包、作用域、类、导入、诊断。
# 3) 静态运行时/静态模块组合。
# 4) 多模块导入链接与 tests/aot/project 示例项目。
#
# 用法：bash tests/aot/run.sh
# =====================================================================
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
DIST="$REPO_ROOT/build/dist"
WORK="$REPO_ROOT/build/aot_work"

if [[ ! -x "$PYCP" ]]; then echo "ERROR: 找不到 $PYCP" >&2; exit 2; fi
if [[ ! -d "$DIST/include" || ! -d "$DIST/lib" ]]; then echo "ERROR: 缺少 $DIST" >&2; exit 2; fi

pass=0; fail=0; xfail_count=0; TIMEOUT=60

norm() { sed -E 's/0x[0-9a-fA-F]+/0xADDR/g'; }
strip_source_block() {
	awk '{ l[NR]=$0 } END {
		for (i=1; i<=NR; i++) {
			if (l[i] ~ /^File ".*", line [0-9]+$/) { skip[i]=1; continue }
			if (l[i] == "    ^") { skip[i]=1; continue }
		}
		for (i=1; i<=NR-1; i++) {
			if (l[i+1] == "    ^" && l[i] !~ /^File /) skip[i]=1
		}
		for (i=1; i<=NR; i++) if (!skip[i]) print l[i]
	}'
}

emit_and_build() {
	local script="$1" outdir="$2"; shift 2
	local dir base
	dir="$(dirname "$script")"; base="$(basename "$script" .pycp)"
	rm -rf "$outdir"; mkdir -p "$(dirname "$outdir")"
	if ! ( cd "$dir" && timeout "$TIMEOUT" "$PYCP" -m aot "$base.pycp" "$outdir" "$@" ) >/dev/null 2>&1; then return 1; fi
	if ! cmake -S "$outdir" -B "$outdir/bld" -DPYCP_DIST="$DIST" >/dev/null 2>&1; then return 1; fi
	if ! cmake --build "$outdir/bld" -j8 >/dev/null 2>&1; then return 1; fi
	[[ -x "$outdir/bld/$base" ]]
}

two_way() {
	local label="$1" script="$2" xfail=0 work
	if [[ "${3:-}" == "1" ]]; then xfail=1; shift 3; else shift 2; fi
	local dir base
	dir="$(dirname "$script")"; base="$(basename "$script" .pycp)"
	work="$WORK/$label"; rm -rf "$work"; mkdir -p "$work"
	local vm_out vm_rc aot_out aot_rc ok=1
	vm_out="$( cd "$dir" && timeout "$TIMEOUT" "$PYCP" "$base.pycp" 2>&1 )"; vm_rc=$?
	if ! emit_and_build "$script" "$work/aot" "$@"; then echo "[FAIL] $label（生成/编译失败）"; fail=$((fail+1)); return; fi
	aot_out="$( cd "$dir" && timeout "$TIMEOUT" "$work/aot/bld/$base" 2>&1 )"; aot_rc=$?
	local nvm naot
	nvm="$(printf '%s' "$vm_out" | strip_source_block | norm)"
	naot="$(printf '%s' "$aot_out" | strip_source_block | norm)"
	[[ "$nvm" == "$naot" ]] || ok=0
	[[ "$vm_rc" -eq "$aot_rc" ]] || ok=0
	if [[ $ok -eq 1 ]]; then echo "[PASS] $label（VM/AOT 一致，rc=$vm_rc）"; pass=$((pass+1))
	elif [[ "$xfail" -eq 1 ]]; then
		echo "[XFAIL] $label（已知生成器限制：loop 表达式值）"; xfail_count=$((xfail_count+1))
	else echo "[FAIL] $label"; echo "rc: VM=$vm_rc AOT=$aot_rc"
		echo "--- VM ---"; echo "$nvm"; echo "--- AOT ---"; echo "$naot"; fail=$((fail+1)); fi
}

rm -rf "$WORK"; mkdir -p "$WORK"

echo "== 1) VM / AOT 行为一致性 =="
for c in expressions control_flow functions scopes classes imports type_hints bitwise; do
	two_way "core_$c" "$SCRIPT_DIR/core/$c.pycp"
done
two_way "core_native_methods" "$SCRIPT_DIR/core/native_methods.pycp"
NATIVE_OUT="$( cd "$SCRIPT_DIR/core" && timeout "$TIMEOUT" "$PYCP" native_methods.pycp 2>&1 )"
NATIVE_OK=1
for line in "sub bcd def de True" "prefix True True" "digit True False False" \
            "int True True False" "float True True False" \
            "list 3 4 True False" "map True False True False 2"; do
	[[ "$NATIVE_OUT" == *"$line"* ]] || NATIVE_OK=0
done
if [[ $NATIVE_OK -eq 1 ]]; then echo "[PASS] native method values"; pass=$((pass+1))
else echo "[FAIL] native method values"; echo "$NATIVE_OUT"; fail=$((fail+1)); fi
# argparse 是 stdlib 包：用静态模块把依赖编进 exe，避免运行时按 cwd 找不到
# argparse.so（与 tests/aot/import 的静态链接场景一致）。
two_way "core_argparse_use" "$SCRIPT_DIR/core/argparse_use.pycp" --compile-modules=static
for spec in "match|patterns.pycp" "loops|loops.pycp" "classes_objects|operators.pycp"; do
	suite="${spec%%|*}"; casefile="${spec##*|}"
	two_way "reuse_${suite}_${casefile%.pycp}" "$REPO_ROOT/tests/$suite/$casefile"
done
# 已知限制：loop { break value } 的表达式值在 AOT 中未正确下放。
two_way "reuse_loop_expr_loop_value" "$REPO_ROOT/tests/loop_expr/loop_value.pycp" 1

echo "== 2) 生成形态断言 =="
shape_ok=1
check_gen() {
	local file="$1"; shift
	if [[ ! -f "$file" ]]; then echo "  MISSING generated: $file"; shape_ok=0; return; fi
	for pat in "$@"; do
		if ! grep -Fq "$pat" "$file"; then echo "  MISSING: $pat ($file)"; shape_ok=0; fi
	done
}
check_gen "$WORK/core_expressions/aot/__pycp_main.gen.cpp" \
	'Extension::CompileArgs' 'static Pycp::Object* g_c[' 'Pycp::Scope self{' \
	'Pycp::OwnedScope __scope;' 'Pycp::Call(' 'Pycp::NewFunction(' \
	'Pycp::FnFlags::' 'PYCP_MODULE_EXPORT'
check_gen "$WORK/core_functions/aot/__pycp_main.gen.cpp" 'Pycp::NewClosure('
check_gen "$WORK/core_classes/aot/__pycp_main.gen.cpp" 'Pycp::Class::New('
check_gen "$WORK/core_control_flow/aot/__pycp_main.gen.cpp" 'while (true) {'
for pat in 'os_view' 'goto L_' 'PycpFastStack' 'pycp_bind_native_args' 'g_mod_view' 'PycpOwned' 'pycp_call_method'; do
	if grep -Fq "$pat" "$WORK/core_expressions/aot/__pycp_main.gen.cpp"; then
		echo "  LEFTOVER: $pat"; shape_ok=0
	fi
done
if [[ $shape_ok -eq 1 ]]; then echo "[PASS] 生成形态（CompileArgs/常量池/类/闭包/循环）"; pass=$((pass+1))
else echo "[FAIL] 生成形态断言"; fail=$((fail+1)); fi

echo "== 3) 静态运行时 + 静态模块 =="
if emit_and_build "$SCRIPT_DIR/core/functions.pycp" "$WORK/static_aot" \
	--compile-runtime=static --compile-modules=static; then
	STATIC_OUT="$( cd "$SCRIPT_DIR/core" && timeout "$TIMEOUT" "$WORK/static_aot/bld/functions" 2>&1 )"
	VM_OUT="$( cd "$SCRIPT_DIR/core" && timeout "$TIMEOUT" "$PYCP" functions.pycp 2>&1 )"
	if [[ "$(printf '%s' "$STATIC_OUT" | norm)" == "$(printf '%s' "$VM_OUT" | strip_source_block | norm)" ]]; then
		echo "[PASS] static 组合与 VM 一致"; pass=$((pass+1))
	else echo "[FAIL] static 组合输出不一致"; fail=$((fail+1)); fi
else echo "[FAIL] static 组合生成/编译失败"; fail=$((fail+1)); fi

echo "== 4) 诊断 =="
if emit_and_build "$SCRIPT_DIR/core/diagnostics.pycp" "$WORK/diag"; then
	DIAG_VM="$( cd "$SCRIPT_DIR/core" && timeout "$TIMEOUT" "$PYCP" diagnostics.pycp 2>&1 )"
	DIAG_AOT="$( cd "$SCRIPT_DIR/core" && timeout "$TIMEOUT" "$WORK/diag/bld/diagnostics" 2>&1 )"
	if [[ "$(printf '%s' "$DIAG_VM" | strip_source_block)" == "$(printf '%s' "$DIAG_AOT" | strip_source_block)" ]]; then
		echo "[PASS] 诊断文案一致（位置块剥离后）"; pass=$((pass+1))
	else echo "[FAIL] 诊断不一致"; fail=$((fail+1)); fi
else echo "[FAIL] 诊断产物编译失败"; fail=$((fail+1)); fi

echo "== 5) 多模块导入 =="
if bash "$SCRIPT_DIR/import/run.sh"; then pass=$((pass+1)); else fail=$((fail+1)); fi

echo "== 6) 示例项目 =="
if bash "$SCRIPT_DIR/project/run.sh"; then pass=$((pass+1)); else fail=$((fail+1)); fi

echo "== 7) 包角色与相对导入 =="
if bash "$SCRIPT_DIR/role/run.sh"; then pass=$((pass+1)); else fail=$((fail+1)); fi

echo ""
echo "RESULT: pass=$pass fail=$fail xfail=$xfail_count"
[[ $fail -eq 0 ]]
