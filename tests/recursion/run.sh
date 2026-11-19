#!/usr/bin/env bash
# =====================================================================
# 递归 / 函数局部作用域 回归套件
# ---------------------------------------------------------------------
# 回归的缺陷：co->names / co->nlocals 在编译函数体【之前】快照，且预扫描
# 只覆盖函数体顶层与 if 分支，导致 for 循环变量、循环/match 体内的赋值目标、
# 以及编译器临时量（$tmp_N_iter / $tmp_N_match）全部不在局部名清单里，
# 运行期被 Environment_Store 落到模块 globals —— 递归重入时互相覆盖。
#
# 覆盖：
#   1) 递归目录树遍历（用户报告的最小复现，每个条目恰好一次）
#   2) 递归 + 嵌套 for（迭代器临时量逐帧独立）
#   3) loop if / loop { } 中的递归
#   4) 递归 + match（scrutinee 与绑定名临时量逐帧独立）
#   5) 嵌套函数捕获外层函数的循环变量（captured 链）
#   6) 两个函数循环体内同名变量交叉调用互不影响
#   7) 作用域规则：只读全局可、容器改全局可、函数内重绑同名全局报 NameError
#   8) AOT / 解释器一致性（shared + static）
#
# 用法：bash tests/recursion/run.sh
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

pass=0
fail=0

FIXTURE_TIMEOUT=30

# 夹具的运行工作目录（用变量而非子 shell，避免计数器在子 shell 中丢失）
CUR_DIR="$SCRIPT_DIR"

# check_ok <name> <script> [期望子串...]
check_ok() {
	local name="$1" script="$2"
	shift 2
	local out rc ok=1 e
	out="$( cd "$CUR_DIR" && timeout "$FIXTURE_TIMEOUT" "$PYCP" "$script" 2>&1 )"
	rc=$?
	[[ $rc -eq 0 ]] || ok=0
	for e in "$@"; do
		[[ "$out" == *"$e"* ]] || ok=0
	done
	if [[ $ok -eq 1 ]]; then
		echo "[PASS] $name"
		pass=$((pass + 1))
	else
		if [[ $rc -eq 124 ]]; then
			echo "[FAIL] $name（超时 ${FIXTURE_TIMEOUT}s，疑似死循环）"
		else
			echo "[FAIL] $name（exit=$rc）"
		fi
		echo "----- output -----"; echo "$out"; echo "------------------"
		fail=$((fail + 1))
	fi
}

# check_reject <name> <script> [期望子串...]   期望非零退出
check_reject() {
	local name="$1" script="$2"
	shift 2
	local out rc ok=1 e
	out="$( cd "$CUR_DIR" && timeout "$FIXTURE_TIMEOUT" "$PYCP" "$script" 2>&1 )"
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

echo "== 1) 递归目录树遍历（用户复现） =="
TREE="$REPO_ROOT/build/recursion_tree"
rm -rf "$TREE"
mkdir -p "$TREE/d1/x" "$TREE/d1/y" "$TREE/d2"
for p in f1.txt f2.txt d1/f3.txt d1/x/f4.txt d1/y/f5.txt d2/f6.txt; do
	printf 'x' > "$TREE/$p"
done
# 目录树共 10 个条目；期望遍历次数 == 去重后的路径数 == 10
CUR_DIR="$TREE" check_ok "递归遍历每个条目恰好一次" "$SCRIPT_DIR/os_walk.pycp" \
	"count 10" "unique 10" "OS_WALK PASS"

echo "== 2) 递归 + 嵌套 for =="
CUR_DIR="$SCRIPT_DIR" check_ok "嵌套 for 的迭代器逐帧独立" for_nested.pycp \
	"n0 0" "n1 7" "n2 21" "n3 49" "tail 3" "FOR_NESTED PASS"

echo "== 3) loop if / loop { } 中的递归 =="
check_ok "while 语义与 loop 表达式中的递归" while_recursion.pycp \
	"n0 0" "n1 1" "n2 4" "n3 11" "n4 26" "loop_expr done" "WHILE PASS"

echo "== 4) 递归 + match =="
check_ok "match 的 scrutinee/绑定临时量逐帧独立" match_recursion.pycp \
	"c0 zero" "c1 one/zero" "c2 two/one/zero" "c3 many/two/one/zero" \
	"bind3 got3<got2<one<end" "MATCH_RECURSION PASS"

echo "== 5) 闭包捕获外层循环变量 =="
check_ok "嵌套函数捕获外层函数的循环变量" closure_loop_var.pycp \
	"capture_loop 6" "capture_body 0,10,20," "capture_match one! other!" "CLOSURE PASS"

echo "== 6) 同名局部变量隔离 =="
check_ok "两函数循环体内同名变量交叉调用互不影响" local_isolation.pycp \
	"f 111" "h 222" "g 22|11|" "ISOLATION PASS"

echo "== 7) 作用域规则（读全局 / 重绑同名 / 容器改全局） =="
check_ok "只读全局与容器改全局" scope_global_read.pycp \
	"read_global True False" "container 3" "rec_read 4" "SCOPE_GLOBAL PASS"
check_reject "函数内重绑同名全局 → NameError" err_global_rebind.pycp \
	"NameError" "name 'total' is not defined"

echo "== 8) AOT / 解释器一致性 =="
if [[ -d "$DIST/include" && -d "$DIST/lib" ]]; then
	# os_walk 依赖 getcwd，不适合 AOT 等价比对，故排除。
	cases="$SCRIPT_DIR/for_nested.pycp|$SCRIPT_DIR/while_recursion.pycp|$SCRIPT_DIR/match_recursion.pycp|$SCRIPT_DIR/closure_loop_var.pycp|$SCRIPT_DIR/local_isolation.pycp"
	if cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
		-DWORK_DIR="$REPO_ROOT/build/recursion_equiv" \
		-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" >/dev/null 2>&1; then
		echo "[PASS] AOT 一致性：递归与局部作用域（shared + static）"
		pass=$((pass + 1))
	else
		echo "[FAIL] AOT 一致性：递归与局部作用域（重跑并显示差异）"
		cmake -DPYCP="$PYCP" -DCASES="$cases" -DMODES="shared;static" \
			-DWORK_DIR="$REPO_ROOT/build/recursion_equiv" \
			-P "$REPO_ROOT/cmake/PycpAotEquivalence.cmake" 2>&1 | tail -50
		fail=$((fail + 1))
	fi
else
	echo "[SKIP] 缺少 $DIST（先执行 cmake --build build --target pycp-dist）"
fi

rm -rf "$TREE"

echo "==================================="
echo "PASS=$pass  FAIL=$fail"
if [[ $fail -gt 0 ]]; then
	exit 1
fi
exit 0
