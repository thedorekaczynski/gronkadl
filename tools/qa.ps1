# tools/qa.ps1 - the one gate before a commit: build, every test, the
# stand-in game, the rendered menu and its design rules, the copy rules
# (tools/check_copy.py), the public check.
#
#   powershell -File tools\qa.ps1            # everything (several minutes)
#   powershell -File tools\qa.ps1 -Quick     # build, tests, design and copy rules, public check
#   powershell -File tools\qa.ps1 -Out dir   # logs and shots somewhere else (default build\qa)
#
# A nonempty output folder gets a fresh run subfolder. The printed output
# path contains <step>.log for each step and summary.txt lists every step with
# its result. Exit code 0 only when every step passed. The harness's shots
# are in the shots subfolder. Look at the ones your change touches.
param([ValidateNotNullOrEmpty()][string]$Out = "build\qa", [switch]$Quick)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
Set-Location -LiteralPath $root
# QA runs behind whatever else the machine is doing: below normal priority,
# and with eight or more logical processors, off the lowest three eighths
# of them. Every step's programs inherit both.
$me = Get-Process -Id $PID
$me.PriorityClass = 'BelowNormal'
$cpus = [Environment]::ProcessorCount
if ($cpus -ge 8 -and $cpus -lt 64) {
    $all = ([long]1 -shl $cpus) - 1
    $kept = ([long]1 -shl [int][Math]::Floor($cpus * 3 / 8)) - 1
    $me.ProcessorAffinity = [IntPtr]($all -band -bnot $kept)
}
# The tests manage their own scratch trees. Never give them an existing tree.
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
if ($Out.Contains('%')) { throw 'The command shell expands percent signs in output paths.' }
[void][IO.Directory]::CreateDirectory($Out)
if (Get-ChildItem -LiteralPath $Out -Force | Select-Object -First 1) {
    $Out = Join-Path $Out ("run-" + [guid]::NewGuid().ToString("N"))
    [void][IO.Directory]::CreateDirectory($Out)
}
Write-Host "QA output: $Out"

$steps = if ($Quick) { @("build", "tests", "python", "design", "copy", "public") }
         else { @("build", "tests", "python", "host", "harness", "standin", "copy", "public") }
$failed = @()
$summary = @()

# cmd does the redirection, so the logs are plain UTF-8 text and the exit
# code is the tool's own.
function Run([string]$cmdline, [string]$log) {
    & cmd /d /v:off /c "$cmdline > `"$log`" 2>&1"
    return $LASTEXITCODE
}

function Run-Step([string]$name) {
    $log = Join-Path $Out "$name.log"
    switch ($name) {
        "build"   { return Run "powershell -NoProfile -File build.ps1" $log }
        "tests"   { return Run "build\gk_tests.exe `"$(Join-Path $Out 'tests-scratch')`"" $log }
        "python"  { return Run "python -m unittest discover -s tools -p test_*.py" $log }
        "host"    { return Run "build\gk_host.exe `"$(Join-Path $Out 'host')`"" $log }
        "harness" { return Run "build\gk_harness.exe `"$(Join-Path $Out 'shots')`"" $log }
        "design"  { return Run "build\gk_harness.exe `"$(Join-Path $Out 'design')`" design" $log }
        "standin" { return Run "build\gk_loader.exe --standin `"$(Join-Path $Out 'standin')`"" $log }
        "copy"    { return Run "python tools\check_copy.py" $log }
        "public"  { return Run "python tools\check_public.py" $log }
    }
}

foreach ($s in $steps) {
    $t = Get-Date
    $code = Run-Step $s
    $secs = ((Get-Date) - $t).TotalSeconds
    $ok = $code -eq 0
    if (-not $ok) { $failed += $s }
    $line = "{0,-8} {1,-4} exit {2,-3} {3,5:n0}s  {4}" -f $s, $(if ($ok) { "PASS" } else { "FAIL" }), $code, $secs, (Join-Path $Out "$s.log")
    $summary += $line
    Write-Host $line
    $summary | Set-Content -LiteralPath (Join-Path $Out "summary.txt")
    # Nothing after a failed build means anything.
    if ($s -eq "build" -and -not $ok) { break }
}

# The failing lines, so the summary says what broke without opening logs.
foreach ($s in $failed) {
    $log = Join-Path $Out "$s.log"
    if (Test-Path -LiteralPath $log) {
        $bad = Select-String -LiteralPath $log -Pattern '^\s*!|FAIL|error' | Select-Object -First 15
        if ($bad) { $summary += ""; $summary += "-- $s --"; $summary += ($bad | ForEach-Object { $_.Line }) }
    }
}
$summary += ""
$summary += $(if ($failed.Count) { "QA FAILED: " + ($failed -join ", ") } else { "QA PASSED" })
$summary | Set-Content -LiteralPath (Join-Path $Out "summary.txt")
Write-Host "QA output: $Out"
Write-Host $summary[-1]
exit $failed.Count
