#!/usr/bin/env bash
# =====================================================================
# os 标准库测试套件（原 filesystem 重命名而来 + 新增能力）
# ---------------------------------------------------------------------
# 覆盖：
#   1) 改名：import os 可用；import filesystem → ImportError
#   2) 文件管理：mkdir / File 写 / copy / rename / move / remove / rmdir
#   3) 元数据/权限：size / stat / mtime / chmod
#   4) 目录切换：chdir 后 getcwd() 反映（用后复原）
#   5) 命令执行：system（继承终端）/ run(shell，捕获输出）/ run(argv，不经 shell)
#   6) 错误路径：remove 目录 → RuntimeError
#   7) AOT 冒烟：pycp -m aot 在改名后仍可用（aot 包自身 import os）
#
# 用法：bash tests/os_module/run.sh
# =====================================================================
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
DIST="$REPO_ROOT/build/dist"
[[ -x "$PYCP" ]] || PYCP="$REPO_ROOT/build/pycp.exe"

if [[ ! -x "$PYCP" ]]; then
	echo "ERROR: 找不到可执行文件 $PYCP（请先执行 cmake --build build）" >&2
	exit 2
fi

OS_NAME="$(uname -s 2>/dev/null || echo unknown)"

pass=0
fail=0

check_ok() {
	local name="$1" script="$2"
	shift 2
	local out rc ok=1 e
	out="$(cd "$SCRIPT_DIR" && "$PYCP" "$script" 2>&1)"
	rc=$?
	[[ $rc -eq 0 ]] || ok=0
	for e in "$@"; do
		[[ "$out" == *"$e"* ]] || ok=0
	done
	if [[ $ok -eq 1 ]]; then
		echo "[PASS] $name"
		pass=$((pass + 1))
	else
		echo "[FAIL] $name（exit=$rc）"
		echo "----- output -----"; echo "$out"; echo "------------------"
		fail=$((fail + 1))
	fi
}

check_reject() {
	local name="$1" script="$2"
	shift 2
	local out rc ok=1 e
	out="$(cd "$SCRIPT_DIR" && "$PYCP" "$script" 2>&1)"
	rc=$?
	[[ $rc -ne 0 ]] || ok=0
	for e in "$@"; do
		[[ "$out" == *"$e"* ]] || ok=0
	done
	if [[ $ok -eq 1 ]]; then
		echo "[PASS] $name"
		pass=$((pass + 1))
	else
		echo "[FAIL] $name（exit=$rc，期望被拒）"
		echo "----- output -----"; echo "$out"; echo "------------------"
		fail=$((fail + 1))
	fi
}

prep_work() {
	rm -rf "$SCRIPT_DIR/work"
	mkdir -p "$SCRIPT_DIR/work"
}

echo "== 1) 改名 =="
check_ok "import os 可用" rename_ok.pycp "OS IMPORT PASS"
check_reject "import filesystem → ImportError" bad_import.pycp "ImportError"

echo "== 2) 文件管理 =="
prep_work
check_ok "mkdir/File/copy/rename/move/remove/rmdir" fileops.pycp \
	"mkdir_ok True" "file_ok True" "copy_ok True" "rename_ok True" \
	"move_ok True" "remove_ok True" "rmdir_ok True" "FILEOPS PASS"

echo "== 3) 元数据 / 权限 =="
prep_work
check_ok "size/stat/mtime/chmod" meta.pycp \
	"size True" "stat_size True" "stat_is_file True" "stat_is_dir False" \
	"mtime_pos True" "chmod_ok True" "META PASS"

echo "== 4) chdir =="
prep_work
check_ok "chdir 后 getcwd() 反映（用后复原）" chdir_demo.pycp \
	"chdir_ok True" "chdir_back True" "CHDIR PASS"

echo "== 5) 命令执行 =="
check_ok "system / run(shell) 捕获与退出码" exec_cmd.pycp \
	"system_ok True" "shell_code True" "shell_out" "shell_err_empty True" \
	"shell_exit True" "EXEC PASS"
if [[ "$OS_NAME" == MINGW* || "$OS_NAME" == MSYS* || "$OS_NAME" == CYGWIN* ]]; then
	check_ok "run(argv)（Windows）" exec_argv_win.pycp \
		"argv_code True" "argv_out" "ARGV PASS"
else
	check_ok "run(argv)（POSIX，不经 shell）" exec_argv_posix.pycp \
		"argv_code True" "argv_out" "argv_missing True" "ARGV PASS"
fi

echo "== 6) 错误路径 =="
prep_work
check_reject "remove 目录 → RuntimeError" err_remove_dir.pycp "RuntimeError"

echo "== 7) AOT 冒烟（改名后 aot 包仍可用） =="
if [[ -d "$DIST/include" && -d "$DIST/lib" ]]; then
	rm -rf "$SCRIPT_DIR/work/aot_out"
	if (cd "$SCRIPT_DIR" && "$PYCP" -m aot rename_ok.pycp "$SCRIPT_DIR/work/aot_out" >/dev/null 2>&1); then
		echo "[PASS] pycp -m aot（aot 包 import os）"
		pass=$((pass + 1))
	else
		echo "[FAIL] pycp -m aot 失败"
		(cd "$SCRIPT_DIR" && "$PYCP" -m aot rename_ok.pycp "$SCRIPT_DIR/work/aot_out" 2>&1 | tail -20)
		fail=$((fail + 1))
	fi
else
	echo "[SKIP] 缺少 $DIST（先执行 cmake --build build --target pycp-dist）"
fi

echo "== 8) 原生结果嵌套索引（GET_ITEM 回归） =="
check_ok "原生调用结果直接取下标" native_index.pycp \
	"nested_is_file True" "nested_size_pos True" "NATIVE INDEX PASS"

echo "== 9) AOT 一致性（原生结果嵌套索引） =="
if [[ -d "$DIST/include" && -d "$DIST/lib" ]]; then
	if cmake -DPYCP="$PYCP" -DCASES="$SCRIPT_DIR/native_index.pycp" -DMODES="shared;static" \
		-DWORK_DIR="$REPO_ROOT/build/os_module_equiv" \
		-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" >/dev/null 2>&1; then
		echo "[PASS] AOT 一致性：原生结果嵌套索引（shared + static）"
		pass=$((pass + 1))
	else
		echo "[FAIL] AOT 一致性：原生结果嵌套索引（重跑并显示差异）"
		cmake -DPYCP="$PYCP" -DCASES="$SCRIPT_DIR/native_index.pycp" -DMODES="shared;static" \
			-DWORK_DIR="$REPO_ROOT/build/os_module_equiv" \
			-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" 2>&1 | tail -40
		fail=$((fail + 1))
	fi
else
	echo "[SKIP] 缺少 $DIST（先执行 cmake --build build --target pycp-dist）"
fi

rm -rf "$SCRIPT_DIR/work"

echo "==================================="
echo "PASS=$pass  FAIL=$fail"
if [[ $fail -gt 0 ]]; then
	exit 1
fi
exit 0
