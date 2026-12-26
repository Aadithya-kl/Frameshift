# Start the scheduler, the demo and the dashboard together. Closing the demo ends all three.
param([Parameter(Mandatory)][string]$Model, [string]$Bin, [string]$Policy = 'hybrid',
      [double]$TargetFps = 60, [switch]$NoDashboard)
$ErrorActionPreference = 'Stop'
if (-not $Bin) {  # beside this script in a release, otherwise the build directory
    $Bin = "$PSScriptRoot\bin"
    if (-not (Test-Path $Bin)) { $Bin = "$env:USERPROFILE\fs-build\gpu\bin" }
}
$Model = (Resolve-Path $Model).Path
foreach ($name in 'frameshift', 'fs_demo', 'fs_dashboard') {
    if (-not (Test-Path "$Bin\$name.exe")) { throw "$Bin\$name.exe is missing. Run scripts\build.ps1 first." }
}
$started = @()
try {
    $serve = Start-Process "$Bin\frameshift.exe" -NoNewWindow -PassThru -ArgumentList @(
        'serve', '--model', "`"$Model`"", '--process', 'fs_demo.exe', '--policy', $Policy, '--target-fps', $TargetFps)
    $started += $serve
    $demo = Start-Process "$Bin\fs_demo.exe" -PassThru -ArgumentList @('--target-fps', $TargetFps)
    $started += $demo
    if (-not $NoDashboard) { $started += Start-Process "$Bin\fs_dashboard.exe" -PassThru }
    while (-not $demo.HasExited) {
        if ($serve.HasExited) { throw 'The scheduler stopped. Its message is above.' }
        Start-Sleep -Milliseconds 300
    }
} finally {
    foreach ($process in $started) { if (-not $process.HasExited) { $process.Kill() } }
}
