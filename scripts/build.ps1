# Configure, build and optionally test outside the source tree.
param([ValidateSet('gpu','cpu')][string]$Preset = 'gpu', [switch]$Test, [string]$Target)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio Build Tools with the C++ workload were not found.' }
if (-not $env:VSCMD_VER) {
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] }
    }
}
Push-Location $root
try {
    cmake --preset $Preset; if ($LASTEXITCODE) { throw 'configure failed' }
    $buildArgs = @('--build', '--preset', $Preset, '-j', '4')
    if ($Target) { $buildArgs += @('--target', $Target) }
    cmake @buildArgs; if ($LASTEXITCODE) { throw 'build failed' }
    if ($Test) { ctest --preset $Preset; if ($LASTEXITCODE) { throw 'tests failed' } }
} finally { Pop-Location }
