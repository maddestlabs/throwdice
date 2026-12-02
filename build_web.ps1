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
    $emsdkCandidatePaths = @(
        $env:EMSDK,
        "C:\emsdk",
        "$env:USERPROFILE\emsdk",
        (Join-Path $PSScriptRoot "emsdk"),
        (Join-Path (Split-Path $PSScriptRoot -Parent) "eatsbits\emsdk"),
        "C:\git\eatsbits\emsdk"
    ) | Where-Object { $_ } | Select-Object -Unique

    $foundEmsdk = $null
    foreach ($cand in $emsdkCandidatePaths) {
        if (Test-Path $cand) {
            $foundEmsdk = $cand
            break
        }
    }

    if ($foundEmsdk) {
        Write-Host "[ThrowDice Web] Found Emscripten SDK at: $foundEmsdk" -ForegroundColor Green
        Write-Host "[ThrowDice Web] Activating emsdk environment variables..." -ForegroundColor Gray
        $batScript = Join-Path $foundEmsdk "emsdk_env.bat"
        $psScript = Join-Path $foundEmsdk "emsdk_env.ps1"
        if (Test-Path $batScript) {
            cmd.exe /c "call `"$batScript`" > nul 2>&1 && set" | ForEach-Object {
                if ($_ -match '^(.*?)=(.*)$') {
                    [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
                }
            }
        } elseif (Test-Path $psScript) {
            . $psScript
        }
    }
}

if (-not (Get-Command emcmake -ErrorAction SilentlyContinue)) {
    throw "emcmake not found in PATH. Activate your Emscripten SDK (emsdk_env.ps1) and retry."
}

if (-not (Get-Command ninja -ErrorAction SilentlyContinue)) {
    try {
        $ninjaDir = python -c "import ninja; print(ninja.BIN_DIR)" 2>$null
        if ($ninjaDir -and (Test-Path $ninjaDir)) {
            $env:PATH = "$ninjaDir;$env:PATH"
        }
        $userBase = python -m site --user-base 2>$null
        if ($userBase) {
            $userScripts = Join-Path $userBase "Scripts"
            if (Test-Path $userScripts) {
                $env:PATH = "$userScripts;$env:PATH"
            }
        }
    } catch {}
}

$generatorArgs = @()
if (Get-Command ninja -ErrorAction SilentlyContinue) {
    $generatorArgs = @("-G", "Ninja")
}

$outDir = "build-web"
$cacheFile = Join-Path $outDir "CMakeCache.txt"
if (-not $Clean -and $generatorArgs.Count -gt 0 -and (Test-Path $cacheFile)) {
    $cachedGen = Select-String -Path $cacheFile -Pattern "^CMAKE_GENERATOR:INTERNAL=(.+)$" -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($cachedGen -and $cachedGen.Matches[0].Groups[1].Value -ne $generatorArgs[1]) {
        Write-Host "[ThrowDice Web] Existing cache uses '$($cachedGen.Matches[0].Groups[1].Value)', switching to '$($generatorArgs[1])' (cleaning $outDir)..." -ForegroundColor Yellow
        $Clean = $true
    }
}

if ($Clean -and (Test-Path $outDir)) {
    Write-Host "[ThrowDice Web] Cleaning $outDir..." -ForegroundColor Yellow
    Remove-Item -Recurse -Force $outDir
}

Write-Host "[ThrowDice Web] Configuring Emscripten build (Backend: $Backend)..." -ForegroundColor Cyan
emcmake cmake -B $outDir -S . @generatorArgs -DTHROWDICE_WEB_BACKEND=$Backend -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { throw "Emscripten CMake configuration failed." }

Write-Host "[ThrowDice Web] Building throwdice_web..." -ForegroundColor Cyan
cmake --build $outDir --target throwdice_web --parallel
if ($LASTEXITCODE -ne 0) { throw "Emscripten build failed." }

# Copy PWA manifest alongside generated HTML/WASM
Copy-Item -Path (Join-Path $PSScriptRoot "web\manifest.json") -Destination (Join-Path $PSScriptRoot "$outDir\manifest.json") -Force

Write-Host "[ThrowDice Web] Built successfully in $outDir\" -ForegroundColor Green
Write-Host "  Note: iOS Safari requires HTTPS for DeviceMotionEvent (accelerometer)." -ForegroundColor Yellow
Write-Host "  Serve $outDir\ over HTTPS to test accelerometer on iPhone/iPad." -ForegroundColor Yellow
