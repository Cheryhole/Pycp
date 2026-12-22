#!/usr/bin/env bash
# Opt-in VM/AOT semantic consistency check. Not part of tests/run.sh.
set -u
ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
PYCP="$ROOT/build/pycp"
DIST="$ROOT/build/dist"
CASE="$ROOT/tests/fixtures/object_centric/short_circuit.pycp"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

"$PYCP" "$CASE" >"$WORK/vm.out" 2>"$WORK/vm.err"
vm_rc=$?
"$PYCP" -m aot "$CASE" "$WORK/aot" >"$WORK/aot_emit.log" 2>&1
emit_rc=$?
if [[ $emit_rc -eq 0 ]]; then
    cmake -S "$WORK/aot" -B "$WORK/aot/bld" -DPYCP_DIST="$DIST" >"$WORK/aot_cfg.log" 2>&1 &&
    cmake --build "$WORK/aot/bld" -j8 >"$WORK/aot_build.log" 2>&1 &&
    "$WORK/aot/bld/short_circuit" >"$WORK/aot.out" 2>"$WORK/aot.err"
    aot_rc=$?
else
    aot_rc=$emit_rc
fi

fail=0
if [[ $vm_rc -ne 0 ]]; then echo "[FAIL] VM run rc=$vm_rc"; cat "$WORK/vm.err"; fail=1; fi
if [[ $aot_rc -ne 0 ]]; then echo "[FAIL] AOT run rc=$aot_rc"; cat "$WORK/aot_emit.log" "$WORK/aot_cfg.log" "$WORK/aot_build.log" "$WORK/aot.err" 2>/dev/null; fail=1; fi
if [[ $fail -eq 0 ]]; then
    if ! diff -u "$WORK/vm.out" "$WORK/aot.out"; then echo "[FAIL] VM/AOT stdout differs"; fail=1; fi
    if ! diff -u "$WORK/vm.err" "$WORK/aot.err"; then echo "[FAIL] VM/AOT stderr differs"; fail=1; fi
fi
if [[ $fail -eq 0 ]] && ! grep -Fq "SEMANTICS PASS" "$WORK/vm.out"; then echo "[FAIL] missing PASS marker"; fail=1; fi
if [[ $fail -eq 0 ]]; then echo "OBJECT CONSISTENCY PASS"; fi
exit $fail
