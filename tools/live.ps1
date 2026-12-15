# tools/live.ps1 - drive gronkadl in a running sandbox game from a shell.
#
#   powershell -File tools\live.ps1 inject          load the newest build (a copy, so the build output stays unlocked)
#   powershell -File tools\live.ps1 unload          ask the loaded build to unload (app/outside.h)
#   powershell -File tools\live.ps1 reload          unload, then inject the newest build
#   powershell -File tools\live.ps1 probes          every Developer probe, as text
#   powershell -File tools\live.ps1 shot <out.png>  a screenshot of the game's screen
#   powershell -File tools\live.ps1 log [lines]     the end of the log
#   powershell -File tools\live.ps1 set <path> <v>  a setting by its config path ("esp.portrait" On),
#                                                   as the menu sets it; autosave keeps it
#   powershell -File tools\live.ps1 menu <where>    open the menu on "Visuals/Players" (or "close")
#   powershell -File tools\live.ps1 movetest <1-7 | forward,left>  which command input moves the player
#                                                   (features/developer/movetest.cpp); stand still
#   powershell -File tools\live.ps1 stonetest [u]   as Ivy: walk to u from the closest enemy, cast
#                                                   Stone Form, steer it, log the landing
#   powershell -File tools\live.ps1 stonetest u key the real thing: walk there, hands off, hold the
#                                                   3 key on the desktop (live_key.ps1); the game
#                                                   casts, the switch's Hold bind steers
#
# A shell started without a desktop (a service, a remote session) can't reach
# the game's window: requests go through files in the data folder
# (app/outside.h), and the screenshot runs as a one-shot task on the desktop.
param(
    [Parameter(Mandatory = $true, Position = 0)][ValidateSet('inject', 'unload', 'reload', 'probes', 'shot', 'log', 'movetest', 'stonetest', 'set', 'menu')][string]$Do,
    [Parameter(Position = 1)][string]$Arg,
    [Parameter(Position = 2)][string]$Value
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path "$PSScriptRoot\..").Path
$build = "$repo\build"
$home2 = if ($env:GRONKADL_HOME) { $env:GRONKADL_HOME } else { "$env:APPDATA\gronkadl" }
$log = "$home2\logs\gronkadl.log"

function Invoke-Inject {
    $dll = "$build\gronkadl.dll"
    $injector = "$build\gk_inject.exe"
    if (-not (Test-Path $dll) -or -not (Test-Path $injector)) { throw "not built: run build.ps1" }
    $dir = "$env:TEMP\gronkadl-live"
    New-Item -ItemType Directory -Force $dir | Out-Null
    $copy = "$dir\gronkadl-$(Get-Date -Format yyyyMMdd-HHmmss).dll"
    Copy-Item $dll $copy
    $pdb = [IO.Path]::ChangeExtension($dll, 'pdb')
    if (Test-Path $pdb) { Copy-Item $pdb ([IO.Path]::ChangeExtension($copy, 'pdb')) }
    & $injector deadlock.exe $copy
    Start-Sleep -Seconds 4
    if (Test-Path $log) { Get-Content $log -Tail 30 }
}

function Invoke-Unload {
    New-Item -ItemType File -Force "$home2\unload.request" | Out-Null
    for ($i = 0; $i -lt 40; $i++) {
        Start-Sleep -Milliseconds 250
        if (-not (Test-Path "$home2\unload.request")) { break }
    }
    if (Test-Path "$home2\unload.request") {
        Remove-Item "$home2\unload.request"
        throw 'nothing picked the request up: is a build with app/outside loaded?'
    }
    Start-Sleep -Seconds 2
    Get-Content $log -Tail 6
}

function Invoke-Probes {
    $out = "$home2\logs\probes.txt"
    $old = if (Test-Path $out) { (Get-Item $out).LastWriteTime } else { [datetime]::MinValue }
    New-Item -ItemType File -Force "$home2\probes.request" | Out-Null
    for ($i = 0; $i -lt 40; $i++) {
        Start-Sleep -Milliseconds 250
        if ((Test-Path $out) -and (Get-Item $out).LastWriteTime -gt $old) { Get-Content $out; return }
    }
    throw 'no answer: is a build with app/outside loaded?'
}

function Invoke-Shot([string]$out) {
    if (-not $out) { throw 'usage: live.ps1 shot <out.png>' }
    $out = [IO.Path]::GetFullPath($out)
    if (Test-Path $out) { Remove-Item $out }
    $script = "$PSScriptRoot\live_shot.ps1"
    $name = 'gronkadl-live-shot'
    $a = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File `"$script`" `"$out`""
    $p = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive
    Register-ScheduledTask -TaskName $name -Action $a -Principal $p -Force | Out-Null
    Start-ScheduledTask -TaskName $name
    for ($i = 0; $i -lt 40 -and -not (Test-Path $out); $i++) { Start-Sleep -Milliseconds 250 }
    Unregister-ScheduledTask -TaskName $name -Confirm:$false
    if (-not (Test-Path $out)) { throw 'no screenshot came back' }
    $out
}

switch ($Do) {
    'inject' { Invoke-Inject }
    'unload' { Invoke-Unload }
    'reload' { Invoke-Unload; Invoke-Inject }
    'probes' { Invoke-Probes }
    'shot' { Invoke-Shot $Arg }
    'log' { Get-Content $log -Tail ($(if ($Arg) { [int]$Arg } else { 40 })) }
    'set' {
        # A setting by its config path, as the menu would set it (and save it).
        if (-not $Arg -or $null -eq $Value) { throw 'usage: live.ps1 set <path> <value>' }
        $since = (Get-Content $log).Count
        [IO.File]::WriteAllText("$home2\set.request", "$Arg=$Value`n")
        for ($i = 0; $i -lt 16; $i++) {
            Start-Sleep -Milliseconds 250
            $line = Get-Content $log | Select-Object -Skip $since | Where-Object { $_ -match "\[outside\] set $([regex]::Escape($Arg))" } | Select-Object -Last 1
            if ($line) { $line; return }
        }
        throw 'no answer: is a build with set requests loaded, and the game drawing?'
    }
    'menu' {
        # Opens the menu on a page ("Visuals/Players"), or "close".
        if (-not $Arg) { throw 'usage: live.ps1 menu <Category/Page[/Tab] | close>' }
        $since = (Get-Content $log).Count
        [IO.File]::WriteAllText("$home2\menu.request", "$Arg`n")
        for ($i = 0; $i -lt 16; $i++) {
            Start-Sleep -Milliseconds 250
            $line = Get-Content $log | Select-Object -Skip $since | Where-Object { $_ -match '\[outside\] menu' } | Select-Object -Last 1
            if ($line) { $line; return }
        }
        throw 'no answer: is a build with menu requests loaded, and the game drawing?'
    }
    'movetest' {
        if ($Arg -notmatch '^([1-7]|-?[0-9.]+,-?[0-9.]+)$') { throw 'usage: live.ps1 movetest <1-7 | forward,left>' }
        $v = if ($Arg -match ',') { 8 } else { $Arg }
        $since = (Get-Content $log).Count
        [IO.File]::WriteAllText("$home2\movetest.request", $Arg)
        for ($i = 0; $i -lt 16; $i++) {
            Start-Sleep -Milliseconds 250
            $line = Get-Content $log | Select-Object -Skip $since | Where-Object { $_ -match "\[movetest\] variant $v.*(MOVED|no move)" } | Select-Object -Last 1
            if ($line) { "$Arg -> $line"; return }
        }
        Get-Content $log -Tail 4
    }
    'stonetest' {
        # Walks Ivy to a standoff (Arg, units; 350 by default) from the closest
        # enemy (features/abilities/stone.cpp), then either presses Stone Form
        # and forces the steering (the maths alone), or with Value 'key' takes
        # its hands off and holds the real 3 key on the desktop
        # (live_key.ps1): the game casts on it and the switch's Hold bind
        # engages the steering, as when you hold it.
        $byKey = $Value -eq 'key'
        $since = (Get-Content $log).Count
        $standoff = if ($Arg) { $Arg } else { '350' }
        [IO.File]::WriteAllText("$home2\stonetest.request", $(if ($byKey) { "$standoff key" } else { $standoff }))
        $pressed = $false
        for ($i = 0; $i -lt 140; $i++) {
            Start-Sleep -Milliseconds 250
            $lines = Get-Content $log | Select-Object -Skip $since | Where-Object { $_ -match '\[stone(test)?\]' }
            if ($byKey -and -not $pressed -and ($lines -match 'ready for the key')) {
                $pressed = $true
                $name = 'gronkadl-live-key'
                $a = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File `"$PSScriptRoot\live_key.ps1`" 3 2500"
                $p = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive
                Register-ScheduledTask -TaskName $name -Action $a -Principal $p -Force | Out-Null
                Start-ScheduledTask -TaskName $name
                Start-Sleep -Seconds 4
                Unregister-ScheduledTask -TaskName $name -Confirm:$false
            }
            if ($lines -match '\[stonetest\] done') { $lines; return }
        }
        $lines
        'no result in 35 s'
    }
}
