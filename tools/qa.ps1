# tools/qa.ps1 - the one gate before a commit: build, every test, the
# stand-in game, the rendered menu and its design rules, the copy rules
# (tools/check_copy.py), the public check.
#
#   powershell -File tools\qa.ps1            # everything
#   powershell -File tools\qa.ps1 -Quick     # build, tests, design and copy rules, public check
#   powershell -File tools\qa.ps1 -Out dir   # logs and shots somewhere else (default build\qa)
#
# After the build the steps run side by side, in lanes: steps in one lane run
# in turn (the two stand-in games never overlap). A nonempty output folder
# gets a fresh run subfolder. The printed output path contains <step>.log for
# each step and summary.txt lists every step with its result. Exit code 0
# only when every step passed. The harness's shots are in the shots
# subfolder. Look at the ones your change touches.
param([ValidateNotNullOrEmpty()][string]$Out = "build\qa", [switch]$Quick)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
Set-Location -LiteralPath $root
# QA runs behind whatever else the machine is doing: below normal priority,
# and with four or more logical processors, on the upper half of them only.
# Every step's programs inherit both.
$me = Get-Process -Id $PID
$me.PriorityClass = 'BelowNormal'
$cpus = [Environment]::ProcessorCount
if ($cpus -ge 4 -and $cpus -lt 64) {
    $all = ([long]1 -shl $cpus) - 1
    $kept = ([long]1 -shl [int][Math]::Floor($cpus / 2)) - 1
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

$order = if ($Quick) { @("build", "tests", "python", "design", "copy", "public") }
         else { @("build", "tests", "python", "host", "harness", "standin", "copy", "public") }
$lanes = if ($Quick) { @(@("tests"), @("design"), @("python"), @("copy"), @("public")) }
         else { @(@("tests"), @("harness"), @("host", "standin"), @("python"), @("copy", "public")) }

function Command-Of([string]$name) {
    switch ($name) {
        "build"   { return "powershell -NoProfile -File build.ps1" }
        "tests"   { return "build\gk_tests.exe `"$(Join-Path $Out 'tests-scratch')`" --jobs 4" }
        "python"  { return "python -m unittest discover -s tools -p test_*.py" }
        "host"    { return "build\gk_host.exe `"$(Join-Path $Out 'host')`"" }
        "harness" { return "build\gk_harness.exe `"$(Join-Path $Out 'shots')`"" }
        "design"  { return "build\gk_harness.exe `"$(Join-Path $Out 'design')`" design" }
        "standin" { return "build\gk_loader.exe --standin `"$(Join-Path $Out 'standin')`"" }
        "copy"    { return "python tools\check_copy.py" }
        "public"  { return "python tools\check_public.py" }
    }
}

# cmd does the redirection, so the logs are plain UTF-8 text and the exit
# code is the tool's own.
function Start-Step([string]$name) {
    $log = Join-Path $Out "$name.log"
    $p = New-Object System.Diagnostics.ProcessStartInfo
    $p.FileName = $env:ComSpec
    $p.Arguments = "/d /v:off /c `"$(Command-Of $name) > `"$log`" 2>&1`""
    $p.UseShellExecute = $false
    $p.CreateNoWindow = $true
    $p.WorkingDirectory = $root
    return @{ name = $name; proc = [System.Diagnostics.Process]::Start($p); started = Get-Date }
}

$results = @{}
$failed = @()
function Done($run) {
    $run.proc.WaitForExit()
    $code = $run.proc.ExitCode
    $secs = ((Get-Date) - $run.started).TotalSeconds
    $ok = $code -eq 0
    $line = "{0,-8} {1,-4} exit {2,-3} {3,5:n0}s  {4}" -f $run.name, $(if ($ok) { "PASS" } else { "FAIL" }), $code, $secs, (Join-Path $Out "$($run.name).log")
    $script:results[$run.name] = $line
    if (-not $ok) { $script:failed += $run.name }
    Write-Host $line
    return $ok
}

$wall = Get-Date
# Nothing after a failed build means anything.
if (Done (Start-Step "build")) {
    $next = @{}
    $running = @{}
    for ($i = 0; $i -lt $lanes.Count; $i++) {
        $next[$i] = 1
        $running[$i] = Start-Step $lanes[$i][0]
    }
    while ($running.Count) {
        Start-Sleep -Milliseconds 100
        foreach ($i in @($running.Keys)) {
            if (-not $running[$i].proc.HasExited) { continue }
            [void](Done $running[$i])
            $running.Remove($i)
            if ($next[$i] -lt $lanes[$i].Count) {
                $running[$i] = Start-Step $lanes[$i][$next[$i]]
                $next[$i]++
            }
        }
    }
}

$summary = @()
foreach ($s in $order) { if ($results.ContainsKey($s)) { $summary += $results[$s] } }
$summary += "{0,-8} {1,5:n0}s" -f "wall", ((Get-Date) - $wall).TotalSeconds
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
Write-Host ("{0,-8} {1,5:n0}s" -f "wall", ((Get-Date) - $wall).TotalSeconds)
Write-Host $summary[-1]
exit $failed.Count
