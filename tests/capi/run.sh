#!/usr/bin/env bash
# CAPI 契约测试：以纯 C 编译链接，验证异常边界与 Result 所有权。
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
DIST="$REPO_ROOT/build/dist"
WORK="$REPO_ROOT/build/capi_test"

rm -rf "$WORK"
mkdir -p "$WORK"

echo "== 1) 纯 C 编译链接（gcc -std=c11） =="
if ! gcc -std=c11 -Wall -Wextra \
	-I "$DIST/include" \
	"$SCRIPT_DIR/capi_test.c" \
	-L "$DIST/lib" -lPycpRuntime \
	-Wl,-rpath,"$DIST/lib" \
	-o "$WORK/capi_test" 2>"$WORK/compile.log"; then
	echo "[FAIL] C 编译/链接失败"
	cat "$WORK/compile.log"
	exit 1
fi
echo "[PASS] C 编译链接"

echo "== 2) 运行契约测试 =="
OUT="$( cd "$WORK" && timeout 30 ./capi_test 2>&1 )"
RC=$?
echo "$OUT" | sed 's/^/  /'
if [[ $RC -eq 0 && "$OUT" == *"0 failure(s)"* ]]; then
	echo "[PASS] CAPI 契约"
else
	echo "[FAIL] CAPI 契约（rc=$RC）"
	exit 1
fi

echo "== 3) 异常不外泄（进程未因 TypeError 崩溃） =="
if [[ "$OUT" == *"Add(int,string) returns error code"* && "$OUT" == *"TypeError classified"* ]]; then
	echo "[PASS] 异常在 C 边界被 catch"
else
	echo "[FAIL] 异常边界异常"
	exit 1
fi

echo "CAPI: ALL PASS"
exit 0
