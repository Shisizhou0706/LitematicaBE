# Deploy the piston A/B test build only (no behavior/resource packs).
# The server already has LitematicaBE_BP / LitematicaBE_RP installed; this script
# copies just the plugin folder so the packs are left untouched.
#
# Requires LITEMATICABE_PISTON_AB=1 in xmake.lua (command prefix becomes /litab).
# The mainline build (=0) uses tools\deploy.ps1 and the /lit prefix.
# Keep this file ASCII-only: Windows PowerShell 5.1 reads BOM-less .ps1 as ANSI.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\deploy-piston-ab.ps1
#   powershell -ExecutionPolicy Bypass -File tools\deploy-piston-ab.ps1 -ServerRoot "D:\path\to\LLBDS"

[CmdletBinding()]
param(
    [string] $ServerRoot = "",
    [switch] $NoStopCheck
)

$ErrorActionPreference = "Stop"

function Step([string] $m) { Write-Host "==> $m" -ForegroundColor Cyan }
function Ok([string] $m)   { Write-Host "  ok   $m" -ForegroundColor Green }
function Bad([string] $m)  { Write-Host "  FAIL $m" -ForegroundColor Red }

$repo = Split-Path $PSScriptRoot -Parent
if ([string]::IsNullOrWhiteSpace($ServerRoot)) {
    $ServerRoot = Join-Path $repo "..\LLBDS-26.60"
}
if (-not (Test-Path $ServerRoot)) { throw "ServerRoot does not exist: $ServerRoot" }
$ServerRoot = (Resolve-Path $ServerRoot).Path

Step "Resolving paths"
$buildDir = Join-Path $repo "bin\LitematicaBE"
$target   = Join-Path $ServerRoot "mods\LitematicaBE"
$fixture  = Join-Path $repo "tests\fixtures\piston.litematic"

foreach ($required in @("LitematicaBE.dll", "manifest.json")) {
    if (-not (Test-Path (Join-Path $buildDir $required))) {
        throw "Missing build artifact: $buildDir\$required (run tools\build.ps1 first)"
    }
}
Ok "build   : $buildDir"
Ok "target  : $target"

if (-not $NoStopCheck) {
    $running = Get-Process -ErrorAction SilentlyContinue | Where-Object {
        $_.ProcessName -match "bedrock_server"
    }
    if ($running) { Bad "server is running: $($running.ProcessName -join ', ')"; throw "Stop the server first." }
    Ok "server not running"
}

Step "Backup (if present)"
if (Test-Path $target) {
    $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
    $backup = Join-Path $ServerRoot ".deploy-backup\piston-ab-$stamp"
    New-Item -ItemType Directory -Force -Path $backup | Out-Null
    Get-ChildItem $target -Force | Copy-Item -Destination $backup -Recurse -Force
    Ok "backup  : $backup"
} else {
    Ok "backup  : nothing to save"
}

Step "Copy plugin (packs untouched)"
New-Item -ItemType Directory -Force -Path $target | Out-Null
Get-ChildItem $buildDir -Force | Copy-Item -Destination $target -Recurse -Force
Ok ("plugin  : {0} files" -f (Get-ChildItem $target -Recurse -File).Count)

Step "Copy fixture"
if (Test-Path $fixture) {
    $schematics = Join-Path $target "schematics"
    New-Item -ItemType Directory -Force -Path $schematics | Out-Null
    Copy-Item $fixture (Join-Path $schematics "piston.litematic") -Force
    Ok "fixture : $schematics\piston.litematic"
} else {
    Write-Host "  warn  fixture not found (run python tools/lit_tools/gen_piston_fixture.py)" -ForegroundColor Yellow
}

Step "Sanity"
$bp = Join-Path $ServerRoot "behavior_packs\LitematicaBE_BP"
$rp = Join-Path $ServerRoot "resource_packs\LitematicaBE_RP"
if (Test-Path $bp) { Ok "BP present (not touched)" } else { Write-Host "  warn  BP missing: ghost blocks will not resolve" -ForegroundColor Yellow }
if (Test-Path $rp) { Ok "RP present (not touched)" } else { Write-Host "  warn  RP missing" -ForegroundColor Yellow }

Write-Host ""
Write-Host "Next:" -ForegroundColor Cyan
Write-Host "  1. Start $ServerRoot\bedrock_server_mod.exe"
Write-Host "  2. Log should show: piston mapping = StructGen (names=1167, families=31, rules=26)"
Write-Host "  3. In game: /litab probe            (piston A/B block)"
Write-Host "  4. In game: /litab load piston.litematic"
Write-Host "  5. In game: /litab place"
Write-Host "  6. Check 4 facings, arm names, sticky arm; then /litab reload to retest"
