# Builds gronkadl with CMake + Ninja under the newest MSVC, into build\.
#   powershell -File build.ps1              configure (once) and build everything
#   powershell -File build.ps1 -Run         ...then render the harness's shots into build\shots
#   powershell -File build.ps1 -Clean       start from an empty build folder
param([switch]$Run, [switch]$Clean, [string]$Config = 'RelWithDebInfo', [string[]]$Target = @())
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$build = Join-Path $root 'build'

if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'No MSVC x64 toolset found.' }
    $env:PATH = (Split-Path $vswhere -Parent) + ';' + $env:PATH
    foreach ($line in (& $env:ComSpec /d /c "call `"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set")) {
        # Windows PowerShell deletes a variable when assigned an empty
        # string. Leave inherited empty values alone, including Git options.
        if ($line -match '^([^=]+)=(.+)$') {
            [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
        }
    }
    # The IDE's CMake and Ninja, when the developer environment did not add them.
    foreach ($tool in @('CMake\CMake\bin', 'CMake\Ninja')) {
        $dir = Join-Path $vs "Common7\IDE\CommonExtensions\Microsoft\$tool"
        if (Test-Path $dir) { $env:PATH = $dir + ';' + $env:PATH }
    }
}
if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }
if (-not (Test-Path (Join-Path $build 'build.ninja'))) {
    & cmake -S $root -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Config"
    if ($LASTEXITCODE) { throw 'CMake configure failed.' }
}
$args = @('--build', $build)
if ($Target.Count) { $args += @('--target') + $Target }
& cmake @args
if ($LASTEXITCODE) { throw 'Build failed.' }
if ($Run) {
    $out = Join-Path $build 'shots'
    New-Item -ItemType Directory -Force $out | Out-Null
    & (Join-Path $build 'gk_harness.exe') $out
    if ($LASTEXITCODE) { throw "Harness failed: $LASTEXITCODE" }
}
