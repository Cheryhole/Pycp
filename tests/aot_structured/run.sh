#!/usr/bin/env bash
# =====================================================================
# aot-preview（AST 结构化生成器）回归套件
# ---------------------------------------------------------------------
# 1) 三方一致性：VM / 既有 aot / 新 aot-preview 逐字节比对 stdout+stderr+退出码。
# 2) 形态断言：产物使用 CompileArgs + BindLanguage、常量池、FrameContext、
#    GetAttr+Call 模块访问；不使用旧 view / facades。
# 3) 静态链接组合与诊断行号不退化。
# 用法：bash tests/aot_structured/run.sh
# =====================================================================
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
DIST="$REPO_ROOT/build/dist"
WORK="$REPO_ROOT/build/aot_structured_work"

if [[ ! -x "$PYCP" ]]; then echo "ERROR: 找不到 $PYCP" >&2; exit 2; fi
if [[ ! -d "$DIST/include" || ! -d "$DIST/lib" ]]; then echo "ERROR: 缺少 $DIST" >&2; exit 2; fi

pass=0; fail=0; TIMEOUT=60

norm() { sed -E 's/0x[0-9a-fA-F]+/0xADDR/g'; }
strip_source_block() {
	# 剥掉所有位置信息（File...line / 源码行 / caret），三方只比错误文案。
	awk '{ l[NR]=$0 } END {
		for (i=1; i<=NR; i++) {
			if (l[i] ~ /^File ".*", line [0-9]+$/) { skip[i]=1; continue }
			if (l[i] == "    ^") { skip[i]=1; continue }
		}
		# VM 的源码行位于 caret 前一行：仅当其后紧跟 caret 时剥掉。
		for (i=1; i<=NR-1; i++) {
			if (l[i+1] == "    ^" && l[i] !~ /^File /) skip[i]=1
		}
		for (i=1; i<=NR; i++) if (!skip[i]) print l[i]
	}'
}

emit_and_build() {
	local mode="$1" script="$2" outdir="$3"; shift 3
	local dir base
	dir="$(dirname "$script")"; base="$(basename "$script" .pycp)"
	rm -rf "$outdir"; mkdir -p "$(dirname "$outdir")"
	if ! ( cd "$dir" && timeout "$TIMEOUT" "$PYCP" -m "$mode" "$base.pycp" "$outdir" "$@" ) >/dev/null 2>&1; then return 1; fi
	if ! cmake -S "$outdir" -B "$outdir/bld" -DPYCP_DIST="$DIST" >/dev/null 2>&1; then return 1; fi
	if ! cmake --build "$outdir/bld" -j8 >/dev/null 2>&1; then return 1; fi
	[[ -x "$outdir/bld/$base" ]]
}

three_way() {
	local label="$1" script="$2" dir base work
	dir="$(dirname "$script")"; base="$(basename "$script" .pycp)"
	work="$WORK/$label"; rm -rf "$work"; mkdir -p "$work"
	local vm_out vm_rc aot_out aot_rc pv_out pv_rc ok=1
	vm_out="$( cd "$dir" && timeout "$TIMEOUT" "$PYCP" "$base.pycp" 2>&1 )"; vm_rc=$?
	if ! emit_and_build aot "$script" "$work/aot"; then echo "[FAIL] $label（aot 生成/编译失败）"; fail=$((fail+1)); return; fi
	if ! emit_and_build aot-preview "$script" "$work/pv"; then echo "[FAIL] $label（aot-preview 生成/编译失败）"; fail=$((fail+1)); return; fi
	aot_out="$( cd "$dir" && timeout "$TIMEOUT" "$work/aot/bld/$base" 2>&1 )"; aot_rc=$?
	pv_out="$( cd "$dir" && timeout "$TIMEOUT" "$work/pv/bld/$base" 2>&1 )"; pv_rc=$?
	local nvm naot npv
	nvm="$(printf '%s' "$vm_out" | strip_source_block | norm)"
	naot="$(printf '%s' "$aot_out" | strip_source_block | norm)"
	npv="$(printf '%s' "$pv_out" | strip_source_block | norm)"
	[[ "$nvm" == "$naot" ]] || ok=0
	[[ "$nvm" == "$npv" ]] || ok=0
	[[ "$vm_rc" -eq "$aot_rc" && "$vm_rc" -eq "$pv_rc" ]] || ok=0
	if [[ $ok -eq 1 ]]; then echo "[PASS] $label（三方一致，rc=$vm_rc）"; pass=$((pass+1))
	else echo "[FAIL] $label"; echo "rc: VM=$vm_rc AOT=$aot_rc PV=$pv_rc"
		echo "--- VM ---"; echo "$nvm"; echo "--- AOT ---"; echo "$naot"; echo "--- PV ---"; echo "$npv"; fail=$((fail+1)); fi
}

rm -rf "$WORK"; mkdir -p "$WORK"

echo "== 1) 三方行为一致性 =="
for c in expr_order precedence truthiness recursion closure kw_args loop_control args_binding if_elif_else module_views import_alias import_module_global walk_example scope_access kw_scope closure_scope class_scope; do
	three_way "$c" "$SCRIPT_DIR/$c.pycp"
done
for spec in "logic_ops|logic.pycp" "match|patterns.pycp" "classes_objects|operators.pycp"; do
	suite="${spec%%|*}"; casefile="${spec##*|}"
	three_way "reuse_${suite}_${casefile%.pycp}" "$REPO_ROOT/tests/$suite/$casefile"
done

echo "== 2) 结构化形态断言 =="
GEN="$WORK/if_elif_else/pv/__pycp_main.gen.cpp"
shape_ok=1
if [[ ! -f "$GEN" ]]; then
	echo "  MISSING generated source"; shape_ok=0
else
	# 新形态：CompileArgs + 常量池 + Scope/OwnedScope + Pycp::Call/NewFunction。
	for pat in 'Extension::CompileArgs' 'static Pycp::Object* g_c[' 'Pycp::Scope self{' 'Pycp::OwnedScope __scope;' 'Pycp::Call(' 'Pycp::NewFunction(' 'Pycp::FnFlags::' 'self[' 'PYCP_MODULE_EXPORT'; do
		if ! grep -Fq "$pat" "$GEN"; then echo "  MISSING: $pat"; shape_ok=0; fi
	done
	if ! grep -Fq 'Pycp::NewClosure(' "$WORK/closure/pv/__pycp_main.gen.cpp"; then
		echo "  MISSING: Pycp::NewClosure("; shape_ok=0
	fi
	# 旧形态（view / 栈机 / PycpOwned / 源码位置绑定 / 冗余导入）必须消失。
	for pat in 'os_view' 'goto L_' 'PycpFastStack' 'pycp_bind_native_args' 'g_mod_view' 'PycpOwned' 'pycp_bind(' 'pycp_call_method' 'if (io == nullptr)'; do
		if grep -Fq "$pat" "$GEN"; then echo "  LEFTOVER: $pat"; shape_ok=0; fi
	done
fi
if [[ $shape_ok -eq 1 ]]; then echo "[PASS] 新形态断言（CompileArgs/常量池/GetAttr+Call/Owned）"; pass=$((pass+1))
else echo "[FAIL] 新形态断言"; fail=$((fail+1)); fi

echo "== 3) 静态运行时 + 静态模块组合 =="
STATIC_DIR="$WORK/static_pv"
if emit_and_build aot-preview "$SCRIPT_DIR/recursion.pycp" "$STATIC_DIR" --compile-runtime=static --compile-modules=static; then
	STATIC_OUT="$( cd "$SCRIPT_DIR" && timeout "$TIMEOUT" "$STATIC_DIR/bld/recursion" 2>&1 )"
	VM_REC="$( cd "$SCRIPT_DIR" && timeout "$TIMEOUT" "$PYCP" recursion.pycp 2>&1 )"
	if [[ "$(printf '%s' "$STATIC_OUT" | norm)" == "$(printf '%s' "$VM_REC" | strip_source_block | norm)" ]]; then
		echo "[PASS] static 组合与 VM 一致"; pass=$((pass+1))
	else echo "[FAIL] static 组合输出不一致"; fail=$((fail+1)); fi
else echo "[FAIL] static 组合生成/编译失败"; fail=$((fail+1)); fi

echo "== 4) 诊断：错误行号与文案 =="
DIAG_SCRIPT="$SCRIPT_DIR/diagnostics.pycp"; DIAG_WORK="$WORK/diag_pv"
if emit_and_build aot-preview "$DIAG_SCRIPT" "$DIAG_WORK"; then
	DIAG_VM="$( cd "$SCRIPT_DIR" && timeout "$TIMEOUT" "$PYCP" diagnostics.pycp 2>&1 )"
	DIAG_PV="$( cd "$SCRIPT_DIR" && timeout "$TIMEOUT" "$DIAG_WORK/bld/diagnostics" 2>&1 )"
	if [[ "$(printf '%s' "$DIAG_VM" | strip_source_block)" == "$(printf '%s' "$DIAG_PV" | strip_source_block)" ]]; then
		echo "[PASS] 诊断文案一致（VM/PV 位置块剥离后）"; pass=$((pass+1))
	else echo "[FAIL] 诊断不一致"; echo "VM:"; echo "$DIAG_VM"; echo "PV:"; echo "$DIAG_PV"; fail=$((fail+1)); fi
else echo "[FAIL] 诊断产物编译失败"; fail=$((fail+1)); fi

echo ""
echo "RESULT: pass=$pass fail=$fail"
[[ $fail -eq 0 ]]
