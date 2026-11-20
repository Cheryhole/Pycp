#!/usr/bin/env bash
# 多模块 AOT 导入：直接链接 / 依赖静态库链接 / 生成的 CMake 项目。
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$HERE/../../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
DIST="$REPO_ROOT/build/dist"
WORK="$REPO_ROOT/build/aot_module_import_work"
ENTRY="$HERE/a_entry.pycp"

if [[ ! -x "$PYCP" || ! -d "$DIST/include" ]]; then
	echo "ERROR: 缺少 build/pycp 或 build/dist" >&2; exit 2
fi

rm -rf "$WORK"; mkdir -p "$WORK"; cd "$WORK" || exit 2
pass=0; fail=0

"$PYCP" -m aot "$ENTRY" a_entry --compile-modules=static >/dev/null || {
	echo "ERROR: -m aot 失败" >&2; exit 2
}

if [[ -f a_entry/CMakeLists.txt && -f a_entry/__pycp_main.gen.cpp && -f a_entry/b_dep.gen.cpp ]]; then
	echo "[PASS] 生成目录包含 CMakeLists.txt 与全部 .gen.cpp"; pass=$((pass+1))
else
	echo "[FAIL] 生成目录缺少文件"; fail=$((fail+1))
fi

cp -r "$DIST/stdlib" ./stdlib
CXXFLAGS="-std=c++17 -I $DIST/include"
LDFLAGS="-L $DIST/lib -lPycpRuntime -Wl,-rpath,$DIST/lib"
BUILTIN_STATIC="$(find "$DIST/lib" -name 'libPycpExt_*.a' | sort | tr '\n' ' ')"
REG_STUB=""
[[ -f a_entry/__pycp_builtin_reg.gen.cpp ]] && REG_STUB="a_entry/__pycp_builtin_reg.gen.cpp"
[[ -f a_entry/__pycp_modules_reg.gen.cpp ]] && REG_STUB="$REG_STUB a_entry/__pycp_modules_reg.gen.cpp"

check() {
	local label="$1" exe="$2"
	if [[ ! -x "./$exe" ]]; then echo "[FAIL] $label（未生成）"; fail=$((fail+1)); return; fi
	local out rc
	out="$(./"$exe" 2>&1)"; rc=$?
	if [[ $rc -eq 0 && "$out" == *"AOT IMPORT PASS"* ]]; then
		echo "[PASS] $label"; pass=$((pass+1))
	else
		echo "[FAIL] $label (exit=$rc)"; echo "$out"; fail=$((fail+1))
	fi
}

g++ $CXXFLAGS a_entry/__pycp_main.gen.cpp a_entry/b_dep.gen.cpp \
	$REG_STUB $BUILTIN_STATIC $LDFLAGS -o aot_direct 2>&1 | head -5
check "多个 .gen.cpp 直接链接后 import" aot_direct

g++ $CXXFLAGS -c a_entry/b_dep.gen.cpp -o b_dep.o 2>&1 | head -5 &&
	ar rcs libb_dep.a b_dep.o
g++ $CXXFLAGS a_entry/__pycp_main.gen.cpp $REG_STUB -L. -lb_dep \
	$BUILTIN_STATIC $LDFLAGS -o aot_static 2>&1 | head -5
check "依赖编为静态库后 import（无 --whole-archive）" aot_static

PROJ="$WORK/a_entry"
if cmake -S "$PROJ" -B "$PROJ/build" -DPYCP_DIST="$DIST" >/dev/null 2>&1 &&
	cmake --build "$PROJ/build" -j8 >/dev/null 2>&1; then
	check "生成的 CMake 项目构建并运行" a_entry/build/a_entry
else
	echo "[FAIL] 生成的 CMake 项目构建失败"; fail=$((fail+1))
fi

echo "IMPORT RESULT: pass=$pass fail=$fail"
[[ $fail -eq 0 ]]
