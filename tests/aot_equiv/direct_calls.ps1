$pycp = "D:\Desktop\Pycp\build\dist\pycp.exe"
$root = "d:/Desktop/Pycp"
$W = "$root/build/cmp_direct"
Remove-Item -Recurse -Force $W -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Path $W | Out-Null
Push-Location $root

$cases = @(
	"tests/recursion/closure_loop_var.pycp",
	"tests/recursion/err_global_rebind.pycp",
	"tests/recursion/for_nested.pycp",
	"tests/recursion/local_isolation.pycp",
	"tests/recursion/match_recursion.pycp",
	"tests/recursion/scope_global_read.pycp",
	"tests/recursion/while_recursion.pycp",
	"tests/classes_objects/closure_capture.pycp",
	"tests/classes_objects/operators.pycp",
	"tests/native_args/ok_kwonly.pycp",
	"tests/native_args/ok_rest.pycp",
	"tests/native_args/ok_builtin.pycp",
	"tests/booleans/boolean_truthiness.pycp",
	"tests/functions/func_anon.pycp"
)

$pass = 0
$fail = 0
foreach ($c in $cases) {
	$tag = [System.IO.Path]::GetFileNameWithoutExtension($c)
	$outs = @{}
	$rcs = @{}
	$bad = $false
	foreach ($mode in @("on", "off")) {
		$d = "$W/${tag}_$mode"
		& $pycp -m aot $c $d --aot-direct-calls=$mode 2>&1 | Out-Null
		if ($LASTEXITCODE -ne 0) { Write-Output "[FAIL] $tag (${mode}: generate)"; $bad = $true; break }
		& cmake -S $d -B "$d/b" -G "MinGW Makefiles" 2>&1 | Out-Null
		$bl = & cmake --build "$d/b" -j12 2>&1
		if ($LASTEXITCODE -ne 0) { Write-Output "[FAIL] $tag (${mode}: build)"; ($bl | Select-String "error:" | Select-Object -First 3); $bad = $true; break }
		$exe = Get-ChildItem "$d/b" -Filter *.exe | Select-Object -First 1
		if ($exe -eq $null) { Write-Output "[FAIL] $tag (${mode}: no exe)"; $bad = $true; break }
		$outs[$mode] = & $exe.FullName 2>&1
		$rcs[$mode] = $LASTEXITCODE
	}
	if ($bad) { $fail++; continue }
	$diff = Compare-Object $outs["on"] $outs["off"]
	if ($rcs["on"] -eq $rcs["off"] -and $diff -eq $null) {
		Write-Output "[PASS] $tag (rc=$($rcs['on']), lines=$($outs['on'].Count))"
		$pass++
	} else {
		Write-Output "[FAIL] $tag (rc on=$($rcs['on']) off=$($rcs['off']), diff=$($diff.Count))"
		$diff | Select-Object -First 4
		$fail++
	}
}
Write-Output ("=== direct-call equivalence: PASS={0} FAIL={1} ===" -f $pass, $fail)
Pop-Location
