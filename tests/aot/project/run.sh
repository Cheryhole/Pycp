#!/usr/bin/env bash
# 多模块示例项目：VM 与 AOT 输出一致，并检查生成代码含类/match/循环。
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
DIST="$REPO_ROOT/build/dist"
WORK="$REPO_ROOT/build/aot_project_work"
OUT="$WORK/proj"

if [[ ! -x "$PYCP" || ! -d "$DIST/include" ]]; then
	echo "ERROR: 缺少 build/pycp 或 build/dist" >&2; exit 2
fi

rm -rf "$WORK"; mkdir -p "$WORK"
cd "$HERE" || exit 2
VM_OUT="$(timeout 60 "$PYCP" main.pycp 2>&1)"; VM_RC=$?

if ! timeout 60 "$PYCP" -m aot main.pycp "$OUT" --compile-modules=static >/dev/null 2>&1; then
	echo "[FAIL] -m aot 生成失败"; exit 1
fi
if ! cmake -S "$OUT" -B "$OUT/bld" -DPYCP_DIST="$DIST" >/dev/null 2>&1 ||
   ! cmake --build "$OUT/bld" -j8 >/dev/null 2>&1; then
	echo "[FAIL] 示例项目 CMake 构建失败"; exit 1
fi
AOT_OUT="$(timeout 60 "$OUT/bld/main" 2>&1)"; AOT_RC=$?

ok=1
[[ "$VM_OUT" == "$AOT_OUT" ]] || ok=0
[[ "$VM_RC" -eq "$AOT_RC" ]] || ok=0
[[ "$AOT_OUT" == *"AOT PROJECT PASS"* ]] || ok=0

for pat in 'Pycp::Class::New(' 'CppIterableAdapter(' 'Pycp::Call('; do
	if ! grep -Fq "$pat" "$OUT"/*.gen.cpp; then
		echo "  MISSING generated shape: $pat"; ok=0
	fi
done
if ! grep -Fq 'Pycp::Class::New(' "$OUT/shapes.gen.cpp"; then
	echo "  MISSING class in shapes.gen.cpp"; ok=0
fi

if [[ $ok -eq 1 ]]; then
	echo "[PASS] 多模块示例项目（类/match/循环/导入，VM/AOT 一致）"
else
	echo "[FAIL] 示例项目不一致 (rc: VM=$VM_RC AOT=$AOT_RC)"
	echo "--- VM ---"; echo "$VM_OUT"; echo "--- AOT ---"; echo "$AOT_OUT"
	exit 1
fi
