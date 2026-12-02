<#
.SYNOPSIS
    Build script for ThrowDice (Windows Native WebGPU).
#>

[CmdletBinding()]
param (
    [switch]$Clean,
    [ValidateSet("Release", "Debug", "RelWithDebInfo")]
    [string]$Config = "Release",
    [switch]$Run,
    [switch]$NoLaunch,
    [switch]$NoRun
)

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$buildTimer = [System.Diagnostics.Stopwatch]::StartNew()

Write-Host "==========================================================================================" -ForegroundColor Cyan
Write-Host "  ThrowDice -- 3D Dice & Motion Physics Build" -ForegroundColor Cyan
Write-Host "==========================================================================================" -ForegroundColor Cyan

if ($Clean -and (Test-Path "build")) {
    Write-Host "[ThrowDice] Cleaning build directory..." -ForegroundColor Yellow
    Remove-Item -Recurse -Force "build"
}

$runningApp = Get-Process -Name "throwdice" -ErrorAction SilentlyContinue
if ($runningApp) {
    Write-Host "[ThrowDice] Stopping running instance to allow binary overwrite..." -ForegroundColor Yellow
    $runningApp | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 250
}

cmake -B build -S .
if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed." }

cmake --build build --config $Config --target throwdice --parallel
if ($LASTEXITCODE -ne 0) { throw "CMake build failed." }

$exeDir = Join-Path $PSScriptRoot "build\$Config"
if (-not (Test-Path (Join-Path $exeDir "throwdice.exe"))) {
    $exeDir = Join-Path $PSScriptRoot "build"
}
$exePath = Join-Path $exeDir "throwdice.exe"

$buildTimer.Stop()
$elapsed = $buildTimer.Elapsed
$formattedTime = "{0:D2}m {1:D2}.{2:D3}s" -f $elapsed.Minutes, $elapsed.Seconds, $elapsed.Milliseconds
$totalSec = [Math]::Round($elapsed.TotalSeconds, 2)
Write-Host ("[ThrowDice] Built successfully in {0} ({1}s): {2}" -f $formattedTime, $totalSec, $exePath) -ForegroundColor Green

if (Test-Path $exePath) {
    $exeItem = Get-Item $exePath
    $sizeMB = [Math]::Round($exeItem.Length / 1MB, 2)
    $sizeKB = [Math]::Round($exeItem.Length / 1KB, 1)
    Write-Host ("[ThrowDice] Binary Size: {0} MB ({1} KB)" -f $sizeMB, $sizeKB) -ForegroundColor Cyan
}

if ($NoRun -or $NoLaunch) {
    Write-Host "[ThrowDice] -NoRun / -NoLaunch specified; skipping execution." -ForegroundColor Gray
    exit 0
}

Write-Host ("[ThrowDice] Launching compiled application: {0}" -f $exePath) -ForegroundColor Green
Start-Process -FilePath $exePath -WorkingDirectory $PSScriptRoot
