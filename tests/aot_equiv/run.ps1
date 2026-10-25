# =====================================================================
# AOT 行为等价回归（pycp 版 AOT vs 解释器）
# ---------------------------------------------------------------------
# 对每个用例：
#   1) 解释器运行得到期望输出；
#   2) `pycp -m aot` 生成 C++ 项目，配置 + 构建 + 运行得到实际输出；
#   3) 归一化后比对 stdout 与退出码。
#
# 归一化内容（两类与语义无关的固有差异）：
#   - 对象地址：<function "x" at 0x...> -> 0xADDR；
#   - 字典渲染顺序：__map__/Map 视图按哈希序遍历，跨进程不稳定，
#     故对形如 { ... } 的行按顶层条目排序后比较。
#
# 用法：powershell -File tests/aot_equiv/run.ps1 [-Pycp <path>]
# 说明：等价判据是【行为】而非字节——RAII 化 / 分类发射会改变生成文本，
#       但不允许改变可观察行为。
# =====================================================================
param(
	[string]$Pycp = "D:\Desktop\Pycp\build\dist\pycp.exe"
)

$root = "D:\Desktop\Pycp"
$work = "$root/build/aot_equiv"

# 用例：@(输入, 可执行文件名)
$cases = @(
	@("tests/aot_import/a_entry.pycp",                 "a_entry"),
	@("tests/booleans/boolean_basic.pycp",             "boolean_basic"),
	@("tests/classes_objects/stacked_decorator.pycp",  "stacked_decorator"),
	@("tests/classes_objects/closure_capture.pycp",    "closure_capture"),
	@("tests/containers/map.pycp",                     "map"),
	@("tests/floats/float_decimal_basic.pycp",         "float_decimal_basic"),
	@("tests/loops/loops.pycp",                        "loops"),
	@("tests/native_args/ok_equality_semantics.pycp",  "ok_equality_semantics"),
	@("tests/match/patterns.pycp",                     "patterns"),
	# 递归族：分类发射与（后续）直调优化的重点回归面
	@("tests/recursion/os_walk.pycp",                  "os_walk"),
	@("tests/recursion/while_recursion.pycp",          "while_recursion"),
	@("tests/recursion/match_recursion.pycp",          "match_recursion"),
	@("tests/recursion/for_nested.pycp",               "for_nested"),
	@("tests/recursion/closure_loop_var.pycp",         "closure_loop_var"),
	@("tests/recursion/local_isolation.pycp",          "local_isolation"),
	@("tests/recursion/scope_global_read.pycp",        "scope_global_read"),
	@("tests/recursion/err_global_rebind.pycp",        "err_global_rebind"),
	# 覆盖面补充：位移 / 成员测试 / 函数 / 容器与 JSON / 控制流 / 类
	@("tests/shift_ops/magic.pycp",                    "magic"),
	@("tests/shift_ops/precedence.pycp",               "precedence"),
	@("tests/in_operator/user_contains.pycp",          "user_contains"),
	@("tests/in_operator/iter_fallback.pycp",          "iter_fallback"),
	@("tests/functions/func_basic.pycp",               "func_basic"),
	@("tests/functions/func_anon.pycp",                "func_anon"),
	@("tests/json/json_basic.pycp",                    "json_basic"),
	@("tests/classes_objects/class_object.pycp",       "class_object"),
	@("tests/classes_objects/operators.pycp",          "operators")
)

function Norm([string]$s) {
	if ($null -eq $s) { return "" }
	$s = $s -replace '0x[0-9a-fA-F]+', '0xADDR'
	$out = New-Object System.Collections.Generic.List[string]
	foreach ($line in ($s -split "`r?`n")) {
		$t = $line.TrimEnd()
		if ($t.Length -ge 2 -and $t.StartsWith("{") -and $t.EndsWith("}")) {
			$inner = $t.Substring(1, $t.Length - 2)
			if ($inner.Length -gt 0) {
				$parts = $inner -split '", "'
				$sorted = $parts | Sort-Object
				$t = "{" + ($sorted -join '", "') + "}"
			}
		}
		$out.Add($t)
	}
	return ($out -join "`n")
}

Push-Location $root
Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Path $work | Out-Null

$script:pass = 0
$script:fail = 0

foreach ($c in $cases) {
	$input = $c[0]
	$exe = $c[1]
	$tag = [System.IO.Path]::GetFileNameWithoutExtension($input)

	# 2) AOT 生成 + 构建（必须先于两次运行：像 os_walk 这类遍历 cwd 的用例，
	#    构建过程会往 cwd 树新增文件，若先跑解释器就会与产物看到不同文件集）。
	$gen = "$work/$tag"
	& $Pycp -m aot $input $gen 2>&1 | Out-Null
	if ($LASTEXITCODE -ne 0) {
		Write-Output "[FAIL] $tag（-m aot 生成失败）"; $script:fail++; continue
	}
	$bdir = "$gen/build"
	& cmake -S $gen -B $bdir -G "MinGW Makefiles" 2>&1 | Out-Null
	$buildLog = & cmake --build $bdir -j12 2>&1
	if ($LASTEXITCODE -ne 0) {
		Write-Output "[FAIL] $tag（cmake 构建失败）"
		Write-Output ($buildLog | Select-Object -Last 10)
		$script:fail++; continue
	}

	# 1) 解释器期望输出（构建后取，保证与产物看到同一文件系统状态）
	$expOut = Norm (& $Pycp $input 2>&1 | Out-String)
	$expRc = $LASTEXITCODE

	# 3) 实际输出（归一化后比较）
	$actOut = Norm (& "$bdir/$exe.exe" 2>&1 | Out-String)
	$actRc = $LASTEXITCODE

	if (($expOut -eq $actOut) -and ($expRc -eq $actRc)) {
		Write-Output "[PASS] $tag"
		$script:pass++
	} else {
		Write-Output "[FAIL] $tag  rc(exp=$expRc act=$actRc)"
		$al = $expOut -split "`n"; $bl = $actOut -split "`n"
		$n = [Math]::Max($al.Length, $bl.Length)
		for ($i = 0; $i -lt $n; $i++) {
			$x = if ($i -lt $al.Length) { $al[$i] } else { "<EOF>" }
			$y = if ($i -lt $bl.Length) { $bl[$i] } else { "<EOF>" }
			if ($x -ne $y) { Write-Output ("  line {0}:`n    exp: {1}`n    act: {2}" -f ($i + 1), $x, $y) }
		}
		$script:fail++
	}
}

Write-Output ("=== aot_equiv: PASS={0} FAIL={1} ===" -f $script:pass, $script:fail)
Pop-Location
if ($script:fail -gt 0) { exit 1 }
exit 0
