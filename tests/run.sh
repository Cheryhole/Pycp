#!/usr/bin/env bash
# Thin wrapper: CMake/CTest is the single source of truth for all tests.
# Builds the configured tree and delegates to ctest; extra arguments are
# forwarded to ctest (e.g. -R language, -L runtime, --parallel 2).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
BUILD_DIR="${PYCP_BUILD_DIR:-$ROOT/build}"

if [[ ! -f "$BUILD_DIR/CTestTestfile.cmake" ]]; then
	echo "ERROR: $BUILD_DIR is not configured; run cmake -S . -B $BUILD_DIR first." >&2
	exit 2
fi

cmake --build "$BUILD_DIR" --parallel "${PYCP_BUILD_JOBS:-3}"
(cd "$BUILD_DIR" && ctest --output-on-failure "$@")
