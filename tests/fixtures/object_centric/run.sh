#!/usr/bin/env bash
# Opt-in VM/AOT semantic consistency check. Not part of tests/run.sh.
set -u
ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
main() {
case "$(uname -s)" in
	MINGW*|MSYS*|CYGWIN*)
		EXE_SUFFIX=".exe"
		export CMAKE_GENERATOR="${CMAKE_GENERATOR:-MinGW Makefiles}"
		;;
	*) EXE_SUFFIX="" ;;
esac
PYCP="$ROOT/build/pycp${EXE_SUFFIX}"
DIST="$ROOT/build/dist"
CASE="$ROOT/tests/fixtures/object_centric/short_circuit.pycp"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/pycp_object_centric.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
export PATH="$ROOT/build:$ROOT/build/dist:$ROOT/build/dist/lib:$ROOT/build/backend:$PATH"

"$PYCP" "$CASE" >"$WORK/vm.out" 2>"$WORK/vm.err"
vm_rc=$?
"$PYCP" -m aot "$CASE" "$WORK/aot" >"$WORK/aot_emit.log" 2>&1
emit_rc=$?
if [[ $emit_rc -eq 0 ]]; then
    cmake -S "$WORK/aot" -B "$WORK/aot/bld" -DPYCP_DIST="$DIST" >"$WORK/aot_cfg.log" 2>&1 &&
    cmake --build "$WORK/aot/bld" -j8 >"$WORK/aot_build.log" 2>&1 &&
    "$WORK/aot/bld/short_circuit${EXE_SUFFIX}" >"$WORK/aot.out" 2>"$WORK/aot.err"
    aot_rc=$?
else
    aot_rc=$emit_rc
fi

# Windows CRLF 与地址表示归一化（对齐 cmake/PycpAotEquivalence.cmake）。
normalize() {
    sed -e 's/\r$//' -e 's/0x[0-9a-fA-F]*/0xADDR/g' "$1"
}
if [[ $aot_rc -eq 0 ]]; then
    normalize "$WORK/vm.out" >"$WORK/vm.out.norm"
    normalize "$WORK/aot.out" >"$WORK/aot.out.norm"
    normalize "$WORK/vm.err" >"$WORK/vm.err.norm"
    normalize "$WORK/aot.err" >"$WORK/aot.err.norm"
fi

fail=0
if [[ $vm_rc -ne 0 ]]; then echo "[FAIL] VM run rc=$vm_rc"; cat "$WORK/vm.err"; fail=1; fi
if [[ $aot_rc -ne 0 ]]; then echo "[FAIL] AOT run rc=$aot_rc"; cat "$WORK/aot_emit.log" "$WORK/aot_cfg.log" "$WORK/aot_build.log" "$WORK/aot.err" 2>/dev/null; fail=1; fi
if [[ $fail -eq 0 ]]; then
    if ! diff -u "$WORK/vm.out.norm" "$WORK/aot.out.norm"; then echo "[FAIL] VM/AOT stdout differs"; fail=1; fi
    if ! diff -u "$WORK/vm.err.norm" "$WORK/aot.err.norm"; then echo "[FAIL] VM/AOT stderr differs"; fail=1; fi
fi
if [[ $fail -eq 0 ]] && ! grep -Fq "SEMANTICS PASS" "$WORK/vm.out"; then echo "[FAIL] missing PASS marker"; fail=1; fi
if [[ $fail -eq 0 ]]; then echo "OBJECT CONSISTENCY PASS"; fi
return $fail
}

if [[ -n "${PYCP_TEST_LOG_DIR:-}" ]]; then
    mkdir -p "$PYCP_TEST_LOG_DIR"
    main 2>&1 | tee "$PYCP_TEST_LOG_DIR/vm-aot.log"
    exit ${PIPESTATUS[0]}
else
    main
fi
