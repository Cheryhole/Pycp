#!/usr/bin/env bash
# =====================================================================
# 对象模型性能基准
# ---------------------------------------------------------------------
# 用法：
#   bash tests/object_model_bench/run.sh before           记录基线
#   bash tests/object_model_bench/run.sh after            记录优化后
#   bash tests/object_model_bench/run.sh compare          对比两次结果
#
# 每个夹具运行 REPS 次，取中位数（秒），附带输出摘要以确认语义一致。
# 结果写入 tests/object_model_bench/<label>.txt。
# =====================================================================
set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
PYCP="$REPO_ROOT/build/pycp"
REPS="${REPS:-5}"
CASES=(int_arith string_concat recursion iteration attr_call)

if [[ ! -x "$PYCP" ]]; then
	echo "ERROR: 找不到 $PYCP" >&2
	exit 2
fi

mode="${1:-compare}"

median() {
	# 接受一行一个数值，输出中位数（保留 4 位小数）
	sort -n | awk -v n="$REPS" '{ a[NR]=$1 } END { printf "%.4f\n", a[int((n+1)/2)] }'
}

run_one() {
	local f="$1"
	local times="" i out ok=1
	local expected=""
	case "$f" in
		int_arith)     expected="int 540003300000" ;;
		recursion)     expected="rec 46368" ;;
		attr_call)     expected="attr 700000" ;;
	esac
	for i in $(seq 1 "$REPS"); do
		local t0 t1
		t0="$(date +%s%N)"
		out="$( cd "$SCRIPT_DIR" && timeout 120 "$PYCP" "$f.pycp" 2>&1 )"
		t1="$(date +%s%N)"
		if [[ $? -ne 0 ]]; then ok=0; fi
		times+="$(( (t1 - t0) / 1000000 ))"$'\n'
	done
	local med
	med="$(printf '%s' "$times" | median)"
	if [[ "$ok" -eq 0 ]]; then
		echo "$f ERROR"
		return 1
	fi
	# 输出摘要校验（对有确定值的夹具）
	local summary=""
	if [[ -n "$expected" ]]; then
		summary="$(printf '%s' "$out" | tail -1)"
		if [[ "$summary" != "$expected" ]]; then
			summary="$summary (MISMATCH expected=$expected)"
		fi
	else
		summary="$(printf '%s' "$out" | tail -1)"
	fi
	printf '%-16s %8s ms   %s\n' "$f" "$med" "$summary"
}

if [[ "$mode" == "before" || "$mode" == "after" ]]; then
	echo "=== 对象模型基准 [$mode] ($(date '+%Y-%m-%d %H:%M')) ===" | tee "$SCRIPT_DIR/$mode.txt"
	echo "REPS=$REPS  pycp=$PYCP" | tee -a "$SCRIPT_DIR/$mode.txt"
	for c in "${CASES[@]}"; do
		run_one "$c" | tee -a "$SCRIPT_DIR/$mode.txt"
	done
elif [[ "$mode" == "compare" ]]; then
	if [[ ! -f "$SCRIPT_DIR/before.txt" || ! -f "$SCRIPT_DIR/after.txt" ]]; then
		echo "ERROR: 缺少 before.txt / after.txt" >&2
		exit 2
	fi
	echo "=== before ==="; cat "$SCRIPT_DIR/before.txt"
	echo "=== after ==="; cat "$SCRIPT_DIR/after.txt"
	echo "=== 加速比（before/after，>1 为提速） ==="
	python3 - "$SCRIPT_DIR/before.txt" "$SCRIPT_DIR/after.txt" <<'PY'
import sys, re
def load(p):
    d = {}
    for line in open(p):
        m = re.match(r'(\S+)\s+([\d.]+)\s+ms', line)
        if m: d[m.group(1)] = float(m.group(2))
    return d
b, a = load(sys.argv[1]), load(sys.argv[2])
for k in sorted(b):
    if k in a and a[k] > 0:
        print(f"  {k:16s} {b[k]/a[k]:.2f}x  ({b[k]} -> {a[k]} ms)")
PY
else
	echo "用法: $0 before|after|compare" >&2
	exit 2
fi
