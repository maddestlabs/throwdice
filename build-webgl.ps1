<#
.SYNOPSIS
    Automated WebAssembly & WebGL2 legacy web build script for ThrowDice.

.DESCRIPTION
    Configures and compiles ThrowDice into a standalone WebAssembly + WebGL2 (OpenGL ES 3.0)
    build using Emscripten without modifying the native or WebGPU build pipelines.
    Targets older browsers and iPadOS 15.2+ / Safari 15.2+ without requiring WebGPU, WASM SIMD,
    or SharedArrayBuffer / COOP-COEP headers.

.PARAMETER Clean
    Cleans previous build-webgl artifacts before configuring.

.PARAMETER NoServe
    Compiles only, skips starting the local dev server and browser launch.

.PARAMETER NoLaunch
    Alias for -NoServe; skips server and browser launch.

.PARAMETER Port
    Port for the local server (default: 8081).

.EXAMPLE
    .\build-webgl.ps1
    .\build-webgl.ps1 -NoServe
    .\build-webgl.ps1 -Port 8081
#>

[CmdletBinding()]
param (
    [switch]$Clean,
    [switch]$NoServe,
    [switch]$NoLaunch,
    [int]$Port = 8081
)

$ErrorActionPreference = "Stop"

$rootDir = $PSScriptRoot
if (-not $rootDir) {
    $rootDir = Get-Location
}
Set-Location $rootDir

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "  ThrowDice WebAssembly & WebGL2 Build Pipeline             " -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan

# ------------------------------------------------------------------
# STEP 1: Verify Emscripten Toolchain
# ------------------------------------------------------------------
Write-Host "`n[*] STEP 1: Verifying Emscripten SDK environment..." -ForegroundColor Yellow

if (-not (Get-Command "emcc" -ErrorAction SilentlyContinue)) {
    $candidateEmsdk = @(
        $env:EMSDK,
        (Join-Path $rootDir "emsdk"),
        "c:\git\eatsbeats\emsdk",
        "c:\git\eatsbits\emsdk",
        "$env:USERPROFILE\emsdk",
        "C:\emsdk"
    ) | Where-Object { $_ } | Select-Object -Unique

    foreach ($cand in $candidateEmsdk) {
        $batScript = Join-Path $cand "emsdk_env.bat"
        $psScript = Join-Path $cand "emsdk_env.ps1"
        if (Test-Path $batScript) {
            Write-Host "    Found EMSDK at '$cand'. Activating..." -ForegroundColor Gray
            cmd.exe /c "call `"$batScript`" > nul 2>&1 && set" | ForEach-Object {
                if ($_ -match '^(.*?)=(.*)$') {
                    [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
                }
            }
            break
        } elseif (Test-Path $psScript) {
            Write-Host "    Found EMSDK at '$cand'. Activating..." -ForegroundColor Gray
            & $psScript | Out-Null
            break
        }
    }
}

if (-not (Get-Command "emcc" -ErrorAction SilentlyContinue)) {
    Write-Error "Emscripten SDK (emcc/emcmake) not found in PATH or standard directories. Please install or activate EMSDK."
    exit 1
}

$emccVer = (emcc --version)[0]
Write-Host "    Found Emscripten: $emccVer" -ForegroundColor Green

# ------------------------------------------------------------------
# STEP 2: Configure & Build Isolated WebGL2 Target
# ------------------------------------------------------------------
$buildDir = Join-Path $rootDir "build-webgl"

if ($Clean -and (Test-Path $buildDir)) {
    Write-Host "`n[*] Cleaning previous WebGL2 build directory ('$buildDir')..." -ForegroundColor Yellow
    Remove-Item -Recurse -Force $buildDir
}

Write-Host "`n[*] STEP 2: Configuring CMake (web-webgl) with Emscripten..." -ForegroundColor Yellow
if (-not (Test-Path $buildDir)) {
    New-Item -ItemType Directory -Path $buildDir | Out-Null
}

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

$buildNinjaPath = Join-Path $buildDir "build.ninja"
if ($Clean -or -not (Test-Path $buildNinjaPath)) {
    Remove-Item -Path (Join-Path $buildDir ".ninja_log*") -Force -ErrorAction SilentlyContinue
    emcmake cmake -S web-webgl -B build-webgl -G Ninja -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) {
        Write-Host "    [Retry] Clearing transient Ninja state files and retrying CMake configure..." -ForegroundColor Yellow
        Remove-Item -Path (Join-Path $buildDir ".ninja_log*") -Force -ErrorAction SilentlyContinue
        Remove-Item -Path (Join-Path $buildDir ".ninja_deps*") -Force -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 300
        emcmake cmake -S web-webgl -B build-webgl -G Ninja -DCMAKE_BUILD_TYPE=Release
        if ($LASTEXITCODE -ne 0) {
            Write-Error "CMake configuration failed."
            exit $LASTEXITCODE
        }
    }
} else {
    Write-Host "    Existing build-webgl/build.ninja found; skipping redundant CMake reconfigure (use -Clean to force)." -ForegroundColor Gray
}

Write-Host "`n[*] STEP 3: Compiling throwdice_webgl (WebGL2 + WASM)..." -ForegroundColor Yellow
$buildStopwatch = [System.Diagnostics.Stopwatch]::StartNew()
cmake --build build-webgl --target throwdice_webgl --config Release --parallel
if ($LASTEXITCODE -ne 0) {
    Write-Error "Compilation failed."
    exit $LASTEXITCODE
}
$buildStopwatch.Stop()
$elapsedSec = [Math]::Round($buildStopwatch.Elapsed.TotalSeconds, 2)

Write-Host "`n[+] WebGL2 build successful in ${elapsedSec}s!" -ForegroundColor Green

# ------------------------------------------------------------------
# Payload Analysis (Raw vs Gzip Wire Transfer)
# ------------------------------------------------------------------
Write-Host "`n========================================================================================" -ForegroundColor Cyan
Write-Host "  ThrowDice WebGL2 Payload Analysis (Wire Footprint)                                    " -ForegroundColor Cyan
Write-Host "========================================================================================" -ForegroundColor Cyan
Write-Host ("  {0,-22} {1,10} {2,12} {3,6}   {4,-46}" -f "ARTIFACT", "RAW SIZE", "GZIP SIZE", "SAVED", "DESCRIPTION") -ForegroundColor White
Write-Host "  --------------------------------------------------------------------------------------" -ForegroundColor Gray

$webArtifacts = @(
    @{ Name = "throwdice_webgl.wasm"; Desc = "WebAssembly Core Binary (WebGL2, no SIMD/threads)" },
    @{ Name = "throwdice_webgl.js";   Desc = "Emscripten JS Runtime Bridge" },
    @{ Name = "index.html";           Desc = "WebGL2 Entry & PWA Host" },
    @{ Name = "manifest.json";        Desc = "Web App Manifest" },
    @{ Name = "icon.svg";             Desc = "App Icon (SVG)" },
    @{ Name = "icon-192.png";         Desc = "PWA / iOS Icon (192px)" },
    @{ Name = "icon-512.png";         Desc = "PWA Icon (512px)" }
)

$totalRaw = 0
$totalWire = 0

foreach ($item in $webArtifacts) {
    $p = Join-Path $buildDir $item.Name
    if (Test-Path $p) {
        $rawBytes = (Get-Item $p).Length
        $totalRaw += $rawBytes

        $rawBuffer = [System.IO.File]::ReadAllBytes($p)
        $ms = New-Object System.IO.MemoryStream
        $gz = New-Object System.IO.Compression.GZipStream($ms, [System.IO.Compression.CompressionMode]::Compress)
        $gz.Write($rawBuffer, 0, $rawBuffer.Length)
        $gz.Close()
        $wireBytes = $ms.ToArray().Length
        $ms.Close()
        $totalWire += $wireBytes

        $savedPct = if ($rawBytes -gt 0) { [math]::Round((1.0 - ($wireBytes / $rawBytes)) * 100.0, 1) } else { 0.0 }
        $rawStr = if ($rawBytes -ge 1MB) { "{0:N2} MB" -f ($rawBytes / 1MB) } else { "{0:N1} KB" -f ($rawBytes / 1KB) }
        $wireStr = if ($wireBytes -ge 1MB) { "{0:N2} MB" -f ($wireBytes / 1MB) } else { "{0:N1} KB" -f ($wireBytes / 1KB) }

        Write-Host ("  {0,-22} {1,10} {2,12} -{3,4}%   {4,-46}" -f $item.Name, $rawStr, $wireStr, $savedPct, $item.Desc) -ForegroundColor Gray
    }
}

Write-Host "  --------------------------------------------------------------------------------------" -ForegroundColor Gray
$totRawStr = if ($totalRaw -ge 1MB) { "{0:N2} MB" -f ($totalRaw / 1MB) } else { "{0:N1} KB" -f ($totalRaw / 1KB) }
$totWireStr = if ($totalWire -ge 1MB) { "{0:N2} MB" -f ($totalWire / 1MB) } else { "{0:N1} KB" -f ($totalWire / 1KB) }
$totSavedPct = if ($totalRaw -gt 0) { [math]::Round((1.0 - ($totalWire / $totalRaw)) * 100.0, 1) } else { 0.0 }
Write-Host ("  {0,-22} {1,10} {2,12} -{3,4}%   {4,-46}" -f "TOTAL PAYLOAD", $totRawStr, $totWireStr, $totSavedPct, "CDN Wire Transfer Footprint") -ForegroundColor Green
Write-Host "========================================================================================`n" -ForegroundColor Cyan

# ------------------------------------------------------------------
# STEP 4: Local Dev Server (Optional)
# ------------------------------------------------------------------
if ($NoServe -or $NoLaunch) {
    Write-Host "[*] Build completed. Server launch skipped (-NoServe / -NoLaunch specified)." -ForegroundColor Gray
    exit 0
}

Write-Host "`n[*] STEP 4: Starting local HTTP server on port $Port..." -ForegroundColor Yellow
Write-Host "`n    [+] ThrowDice WebGL2: http://localhost:$Port/index.html" -ForegroundColor Green

$serverScript = @"
import os, http.server, socketserver

web_dir = r'$buildDir'
if os.path.exists(web_dir):
    os.chdir(web_dir)

class WebGLHandler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {
        **http.server.SimpleHTTPRequestHandler.extensions_map,
        '.wasm': 'application/wasm',
        '.js': 'application/javascript',
        '.mjs': 'application/javascript',
        '.json': 'application/json',
        '.svg': 'image/svg+xml',
        '.data': 'application/octet-stream',
    }

socketserver.TCPServer.allow_reuse_address = True
with socketserver.ThreadingTCPServer(('', $Port), WebGLHandler) as httpd:
    print('Serving WebGL2 HTTP on 0.0.0.0 port $Port...', flush=True)
    while True:
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            break
        except Exception:
            pass
"@

$serverScriptPath = Join-Path $buildDir "serve.py"
Set-Content -Path $serverScriptPath -Value $serverScript

Write-Host "`n[*] Opening browser to http://localhost:$Port/index.html..." -ForegroundColor Cyan
Start-Process "http://localhost:$Port/index.html"
python $serverScriptPath
