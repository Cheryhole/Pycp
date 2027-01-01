#!/usr/bin/env bash
# Thin wrapper for the opt-in VM/AOT semantic consistency CTest case.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
BUILD_DIR="${PYCP_BUILD_DIR:-$ROOT/build}"

if [[ ! -f "$BUILD_DIR/CTestTestfile.cmake" ]]; then
	echo "ERROR: $BUILD_DIR is not configured; run cmake -S . -B $BUILD_DIR first." >&2
	exit 2
fi

cmake --build "$BUILD_DIR" --parallel "${PYCP_BUILD_JOBS:-3}"
(cd "$BUILD_DIR" && ctest -R '^vm_aot_consistency$' --output-on-failure "$@")

if [[ -n "${PYCP_TEST_LOG_DIR:-}" && -f "$BUILD_DIR/test-logs/vm_aot_consistency.log" ]]; then
	mkdir -p "$PYCP_TEST_LOG_DIR"
	cp "$BUILD_DIR/test-logs/vm_aot_consistency.log" "$PYCP_TEST_LOG_DIR/vm-aot.log"
fi
