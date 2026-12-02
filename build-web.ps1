<#
.SYNOPSIS
    Emscripten WebAssembly build script for ThrowDice (iOS Safari & Android Chrome).
.EXAMPLE
    .\build_web.ps1 -Backend WebGPU
    .\build_web.ps1 -Backend WebGL2
    .\build_web.ps1 -Backend WebGPU -Port 8080
    .\build_web.ps1 -NoServe
#>

[CmdletBinding()]
param (
    [switch]$Clean,
    [ValidateSet("WebGPU", "WebGL2")]
    [string]$Backend = "WebGPU",
    [int]$Port = 8080,
    [switch]$NoServe,
    [switch]$NoLaunch
)

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$buildTimer = [System.Diagnostics.Stopwatch]::StartNew()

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

# Copy PWA manifest & app icons alongside generated HTML/WASM
foreach ($asset in @("manifest.json", "icon.svg", "icon-192.png", "icon-512.png")) {
    $srcAsset = Join-Path $PSScriptRoot "web\$asset"
    if (Test-Path $srcAsset) {
        Copy-Item -Path $srcAsset -Destination (Join-Path $PSScriptRoot "$outDir\$asset") -Force
    }
}

$buildTimer.Stop()
$elapsed = $buildTimer.Elapsed
$formattedTime = "{0:D2}m {1:D2}.{2:D3}s" -f $elapsed.Minutes, $elapsed.Seconds, $elapsed.Milliseconds
$totalSec = [Math]::Round($elapsed.TotalSeconds, 2)

Write-Host ""
Write-Host ("[ThrowDice Web] Built successfully in {0} ({1}s) -> {2}\" -f $formattedTime, $totalSec, $outDir) -ForegroundColor Green

# Report full binary and required web bundle file sizes
$requiredFiles = @(
    @{ Name = "throwdice_web.wasm"; Role = "WASM Binary" },
    @{ Name = "throwdice_web.js";   Role = "JS Loader / Runtime" },
    @{ Name = "throwdice_web.html"; Role = "HTML Shell" },
    @{ Name = "manifest.json";      Role = "PWA Manifest" },
    @{ Name = "icon.svg";           Role = "App Icon (SVG)" },
    @{ Name = "icon-192.png";       Role = "PWA / iOS Icon (192px)" },
    @{ Name = "icon-512.png";       Role = "PWA Icon (512px)" }
)

Write-Host "------------------------------------------------------------------------------------------" -ForegroundColor DarkGray
Write-Host ("  {0,-22} {1,12} {2,10}   {3}" -f "File", "Size (KB)", "Size (MB)", "Role") -ForegroundColor Cyan
Write-Host "------------------------------------------------------------------------------------------" -ForegroundColor DarkGray

[long]$totalBytes = 0
foreach ($entry in $requiredFiles) {
    $fullPath = Join-Path (Join-Path $PSScriptRoot $outDir) $entry.Name
    if (Test-Path $fullPath) {
        $bytes = (Get-Item $fullPath).Length
        $totalBytes += $bytes
        $kb = "{0:N1} KB" -f ($bytes / 1KB)
        $mb = "{0:N2} MB" -f ($bytes / 1MB)
        Write-Host ("  {0,-22} {1,12} {2,10}   {3}" -f $entry.Name, $kb, $mb, $entry.Role) -ForegroundColor White
    }
}

Write-Host "------------------------------------------------------------------------------------------" -ForegroundColor DarkGray
$totalKb = "{0:N1} KB" -f ($totalBytes / 1KB)
$totalMb = "{0:N2} MB" -f ($totalBytes / 1MB)
Write-Host ("  {0,-22} {1,12} {2,10}   {3}" -f "TOTAL WEB BUNDLE", $totalKb, $totalMb, "All required deploy files") -ForegroundColor Green
Write-Host "------------------------------------------------------------------------------------------" -ForegroundColor DarkGray
Write-Host "  Note: iOS Safari requires HTTPS for DeviceMotionEvent (accelerometer)." -ForegroundColor Yellow
Write-Host "  Serve $outDir\ over HTTPS to test accelerometer on iPhone/iPad." -ForegroundColor Yellow
Write-Host ""

if ($NoServe -or $NoLaunch) {
    Write-Host "[ThrowDice Web] -NoServe / -NoLaunch specified; skipping local server launch." -ForegroundColor Gray
    exit 0
}

# Pick an available port starting from $Port so a fresh server always starts cleanly
$selectedPort = $Port
for ($try = 0; $try -lt 20; $try++) {
    $listener = $null
    try {
        $listener = [System.Net.Sockets.TcpListener]::new([System.Net.IPAddress]::Loopback, $selectedPort)
        $listener.Start()
        $listener.Stop()
        break
    } catch {
        if ($listener) { try { $listener.Stop() } catch {} }
        $selectedPort++
    }
}

$serveDir = Join-Path $PSScriptRoot $outDir
$appUrl = "http://localhost:$selectedPort/throwdice_web.html"

$pythonCmd = Get-Command python -ErrorAction SilentlyContinue
if (-not $pythonCmd) { $pythonCmd = Get-Command python3 -ErrorAction SilentlyContinue }
if (-not $pythonCmd) { $pythonCmd = Get-Command py -ErrorAction SilentlyContinue }

if ($pythonCmd) {
    Write-Host ("[ThrowDice Web] Starting local HTTP server in new window on http://localhost:{0}/ ..." -f $selectedPort) -ForegroundColor Cyan
    Start-Process -FilePath $pythonCmd.Source `
        -ArgumentList @("-m", "http.server", "$selectedPort", "--directory", $serveDir) `
        -WorkingDirectory $serveDir
} else {
    throw "Python was not found in PATH to launch the local HTTP server. Serve '$serveDir' manually or install Python."
}

Start-Sleep -Milliseconds 500
Write-Host ("[ThrowDice Web] Launching app in browser: {0}" -f $appUrl) -ForegroundColor Green
Start-Process $appUrl
