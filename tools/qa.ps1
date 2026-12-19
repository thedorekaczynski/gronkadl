# tools/qa.ps1 - the one gate before a commit: build, every test, the
# stand-in game, the rendered menu and its design rules, the copy rules
# (tools/check_copy.py), the public check.
#
#   powershell -File tools\qa.ps1            # everything (several minutes)
#   powershell -File tools\qa.ps1 -Quick     # build, tests, design and copy rules, public check
#   powershell -File tools\qa.ps1 -Out dir   # logs and shots somewhere else (default build\qa)
#
# Each step writes <Out>\<step>.log; <Out>\summary.txt lists every step with
# its result. Exit code 0 only when every step passed. The harness's shots
# are in <Out>\shots: look at the ones your change touches.
param([string]$Out = "build\qa", [switch]$Quick)
$ErrorActionPreference = "Continue"
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root
Remove-Item -Recurse -Force $Out -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $Out | Out-Null

$steps = if ($Quick) { @("build", "tests", "ability", "design", "copy", "public") }
         else { @("build", "tests", "ability", "host", "harness", "standin", "copy", "public") }
$failed = @()
$summary = @()

# cmd does the redirection, so the logs are plain UTF-8 text and the exit
# code is the tool's own.
function Run([string]$cmdline, [string]$log) {
    & cmd /c "$cmdline > `"$log`" 2>&1"
    return $LASTEXITCODE
}

function Run-Step([string]$name) {
    $log = Join-Path $Out "$name.log"
    switch ($name) {
        "build"   { return Run "powershell -NoProfile -File build.ps1" $log }
        "tests"   { return Run "build\gk_tests.exe `"$(Join-Path $Out 'tests-scratch')`"" $log }
        "ability" { return Run "python -m unittest discover -s tools -p test_ability*.py" $log }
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
    $summary | Set-Content (Join-Path $Out "summary.txt")
    # Nothing after a failed build means anything.
    if ($s -eq "build" -and -not $ok) { break }
}

# The failing lines, so the summary says what broke without opening logs.
foreach ($s in $failed) {
    $log = Join-Path $Out "$s.log"
    if (Test-Path $log) {
        $bad = Select-String -Path $log -Pattern '^\s*!|FAIL|error' | Select-Object -First 15
        if ($bad) { $summary += ""; $summary += "-- $s --"; $summary += ($bad | ForEach-Object { $_.Line }) }
    }
}
$summary += ""
$summary += $(if ($failed.Count) { "QA FAILED: " + ($failed -join ", ") } else { "QA PASSED" })
$summary | Set-Content (Join-Path $Out "summary.txt")
Write-Host $summary[-1]
exit $failed.Count
