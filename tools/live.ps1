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
#   powershell -File tools\live.ps1 firetest [n]    fire n shots at the closest visible enemy hero,
#                                                   led and straight in turn: fired, hit, flight time
#                                                   (features/developer/firetest.cpp)
#   powershell -File tools\live.ps1 backtest [n]    fire n shots at where a moving enemy hero was a few
#                                                   ticks ago, the command's tick moved back to then and
#                                                   not, in turn: fired, hit (features/developer/backtest.cpp)
#   powershell -File tools\live.ps1 leadtest [s]    for s seconds, score each hero's forecast against
#                                                   where it went, next to standing still and a straight
#                                                   line (features/developer/leadtest.cpp)
#   powershell -File tools\live.ps1 casttest [slot] [n]  cast the ability in slot (1 by default) n
#                                                   times through the cast assist at enemy heroes in
#                                                   its cone: hit or missed, sure or not
#                                                   (features/developer/casttest.cpp)
#   powershell -File tools\live.ps1 console "<cmd>" ...  each line run in the match as if typed in the
#                                                   game's console; "!names" lists every convar
#                                                   (features/developer/consoletest.cpp)
#   powershell -File tools\live.ps1 shop buy|give <item>  buy an item by name (give: with sv_cheats):
#                                                   held, souls, bullet speed before and after
#                                                   (features/developer/shoptest.cpp)
#   powershell -File tools\live.ps1 type team|all <text>  type a chat line on the desktop, as a
#                                                   player would: Enter or Shift+Enter, the text, Enter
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
    [Parameter(Mandatory = $true, Position = 0)][ValidateSet('inject', 'unload', 'reload', 'probes', 'shot', 'log', 'movetest', 'stonetest', 'firetest', 'backtest', 'leadtest', 'casttest', 'set', 'menu', 'console', 'shop', 'type')][string]$Do,
    [Parameter(Position = 1)][string]$Arg,
    [Parameter(Position = 2)][string]$Value,
    [Parameter(Position = 3, ValueFromRemainingArguments = $true)][string[]]$More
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
    # Only the four newest older copies stay (as in loader/app.cpp). One still in
    # the game is locked: it stays, and so does its .pdb.
    Get-ChildItem $dir -Filter 'gronkadl*.dll' | Where-Object Name -ne (Split-Path $copy -Leaf) |
        Sort-Object LastWriteTime -Descending | Select-Object -Skip 4 | ForEach-Object {
            Remove-Item $_.FullName -Force -ErrorAction SilentlyContinue
            if (-not (Test-Path $_.FullName)) {
                Remove-Item ([IO.Path]::ChangeExtension($_.FullName, 'pdb')) -Force -ErrorAction SilentlyContinue
            }
        }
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
    'backtest' {
        # Fires Arg shots (12 by default) at where the visible enemy hero
        # closest to the crosshair was a few ticks ago, the command's tick
        # moved back to then and not, in turn (features/developer/backtest.cpp).
        $shots = if ($Arg) { $Arg } else { '12' }
        if ($shots -notmatch '^[0-9]+$') { throw 'usage: live.ps1 backtest [shots]' }
        $since = (Get-Content $log).Count
        [IO.File]::WriteAllText("$home2\backtest.request", $shots)
        $wait = [int]$shots * 8 + 100
        for ($i = 0; $i -lt $wait; $i++) {
            Start-Sleep -Milliseconds 250
            $lines = Get-Content $log | Select-Object -Skip $since | Where-Object { $_ -match '\[backtest\]' }
            if ($lines -match '\[backtest\] (done|stopped)') { $lines; return }
        }
        $lines
    }
    'firetest' {
        # Fires Arg shots (12 by default) at the visible enemy hero closest to
        # the crosshair, led and straight in turn, and reports what each did
        # (features/developer/firetest.cpp).
        # With h<n> instead: attack held for n commands where the camera points,
        # nothing aimed, and whether the gun's shot counter moved.
        $shots = if ($Arg) { $Arg } else { '12' }
        if ($shots -notmatch '^h?[0-9]+$') { throw 'usage: live.ps1 firetest [shots | h<commands>]' }
        $since = (Get-Content $log).Count
        [IO.File]::WriteAllText("$home2\firetest.request", $shots)
        $wait = [int]($shots -replace 'h', '') * 4 + 60
        for ($i = 0; $i -lt $wait; $i++) {
            Start-Sleep -Milliseconds 250
            $lines = Get-Content $log | Select-Object -Skip $since | Where-Object { $_ -match '\[firetest\]' }
            if ($lines -match '\[firetest\] (done|stopped)') { $lines; return }
        }
        $lines
        'no result'
    }
    'leadtest' {
        # Scores the forecast of every hero the server sends against where it
        # really goes, for Arg seconds (20 by default), next to standing still
        # and a straight line (features/developer/leadtest.cpp).
        $seconds = if ($Arg) { $Arg } else { '20' }
        if ($seconds -notmatch '^[0-9]+$') { throw 'usage: live.ps1 leadtest [seconds]' }
        $since = (Get-Content $log).Count
        [IO.File]::WriteAllText("$home2\leadtest.request", $seconds)
        for ($i = 0; $i -lt ([int]$seconds + 10) * 4; $i++) {
            Start-Sleep -Milliseconds 250
            $lines = Get-Content $log | Select-Object -Skip $since | Where-Object { $_ -match '\[leadtest\]' }
            if ($lines -match '\[leadtest\] done') { $lines; return }
        }
        $lines
        'no result'
    }
    'casttest' {
        # Casts the ability in slot Arg (1 by default) Value times (3 by
        # default) through the cast assist at enemy heroes in its cone, each
        # once it is off cooldown, and scores each: hit or missed, and whether
        # the sure-hit check called it sure (features/developer/casttest.cpp).
        $slot = if ($Arg) { $Arg } else { '1' }
        $casts = if ($Value) { $Value } else { '3' }
        if ($slot -notmatch '^[1-4]$' -or $casts -notmatch '^[0-9]+$') { throw 'usage: live.ps1 casttest [slot 1-4] [casts]' }
        $since = (Get-Content $log).Count
        [IO.File]::WriteAllText("$home2\casttest.request", "$slot $casts")
        # Each cast may wait out a cooldown: up to 100 s a cast.
        for ($i = 0; $i -lt [int]$casts * 400 + 40; $i++) {
            Start-Sleep -Milliseconds 250
            $lines = Get-Content $log | Select-Object -Skip $since | Where-Object { $_ -match '\[casttest\]' }
            if ($lines -match '\[casttest\] done') { $lines; return }
        }
        $lines
        'no result'
    }
    'console' {
        # Each argument is one console line, run in the match in order as if
        # typed in the game's console (features/developer/consoletest.cpp).
        # "!names" writes every convar's name to convars.txt in the data folder.
        $lines = @($Arg, $Value) + $More | Where-Object { $_ }
        if (-not $lines) { throw 'usage: live.ps1 console "<command>" ["<command>" ...]' }
        $since = (Get-Content $log).Count
        [IO.File]::WriteAllText("$home2\console.request", ($lines -join "`n"))
        for ($i = 0; $i -lt 40 + $lines.Count * 8; $i++) {
            Start-Sleep -Milliseconds 250
            $out = Get-Content $log | Select-Object -Skip $since | Where-Object { $_ -match '\[console\]' }
            if ($out -match '\[console\] done') { $out; return }
        }
        $out
        'no result (in a match?)'
    }
    'type' {
        # Types a chat line in the game on the desktop, as a player would
        # (live_type.ps1): Arg team (Enter) or all (Shift+Enter), the rest the
        # text.
        if ($Arg -notin @('team', 'all') -or -not $Value) { throw 'usage: live.ps1 type team|all <text>' }
        $text = ((@($Value) + $More) -join ' ') -replace '"', "'"
        $name = 'gronkadl-live-type'
        $a = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File `"$PSScriptRoot\live_type.ps1`" $Arg `"$text`""
        $p = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive
        Register-ScheduledTask -TaskName $name -Action $a -Principal $p -Force | Out-Null
        Start-ScheduledTask -TaskName $name
        Start-Sleep -Seconds 5
        Unregister-ScheduledTask -TaskName $name -Confirm:$false
        "typed to $Arg`: $text"
    }
    'shop' {
        # Buys (buy) or, with sv_cheats on, gives (give) an item by its name
        # and reports whether it is held, the souls, and the bullet speed
        # before and after (features/developer/shoptest.cpp).
        if ($Arg -notin @('buy', 'give') -or -not $Value) { throw 'usage: live.ps1 shop buy|give <item name>' }
        $name = (@($Value) + $More) -join ' '
        $since = (Get-Content $log).Count
        [IO.File]::WriteAllText("$home2\shop.request", "$Arg $name")
        for ($i = 0; $i -lt 60; $i++) {
            Start-Sleep -Milliseconds 250
            $out = Get-Content $log | Select-Object -Skip $since | Where-Object { $_ -match '\[shop\]' }
            if ($out -match '\[shop\] done') { $out; return }
        }
        $out
        'no result (in a match?)'
    }
}
