<#
.SYNOPSIS
    Emscripten WebAssembly build script for ThrowDice (iOS Safari & Android Chrome).
.EXAMPLE
    .\build_web.ps1 -Backend WebGPU
    .\build_web.ps1 -Backend WebGL2
#>

[CmdletBinding()]
param (
    [switch]$Clean,
    [ValidateSet("WebGPU", "WebGL2")]
    [string]$Backend = "WebGPU"
)

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

if (-not (Get-Command emcmake -ErrorAction SilentlyContinue)) {
    throw "emcmake not found in PATH. Activate your Emscripten SDK (emsdk_env.ps1) and retry."
}

$outDir = "build-web"
if ($Clean -and (Test-Path $outDir)) {
    Write-Host "[ThrowDice Web] Cleaning $outDir..." -ForegroundColor Yellow
    Remove-Item -Recurse -Force $outDir
}

Write-Host "[ThrowDice Web] Configuring Emscripten build (Backend: $Backend)..." -ForegroundColor Cyan
emcmake cmake -B $outDir -S . -DTHROWDICE_WEB_BACKEND=$Backend -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { throw "Emscripten CMake configuration failed." }

Write-Host "[ThrowDice Web] Building throwdice_web..." -ForegroundColor Cyan
cmake --build $outDir --target throwdice_web --parallel
if ($LASTEXITCODE -ne 0) { throw "Emscripten build failed." }

# Copy PWA manifest alongside generated HTML/WASM
Copy-Item -Path (Join-Path $PSScriptRoot "web\manifest.json") -Destination (Join-Path $PSScriptRoot "$outDir\manifest.json") -Force

Write-Host "[ThrowDice Web] Built successfully in $outDir\" -ForegroundColor Green
Write-Host "  Note: iOS Safari requires HTTPS for DeviceMotionEvent (accelerometer)." -ForegroundColor Yellow
Write-Host "  Serve $outDir\ over HTTPS to test accelerometer on iPhone/iPad." -ForegroundColor Yellow
