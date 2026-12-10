<#
.SYNOPSIS
    Deploy LitematicaBE into a Bedrock Dedicated Server (LeviLamina) installation.

.DESCRIPTION
    Copies the built mod and its runtime data into plugins/LitematicaBE.
    The plugin installs and registers its embedded BP/RP when the server starts.
    The plugin directory is backed up before it is updated in place.

    This file is deliberately ASCII-only: Windows PowerShell 5.1 reads .ps1
    without a BOM as ANSI (GBK), which corrupts non-ASCII string literals.

.PARAMETER ServerRoot
    BDS root directory, the one that contains bedrock_server.exe or
    bedrock_server_mod.exe.

.PARAMETER NoBackup
    Skip the backup step (use only when you know the target dirs are disposable).

.PARAMETER NoStopCheck
    Do not abort when a server process is running (the copy will probably fail).

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\deploy.ps1 -ServerRoot 'C:\Users\me\Desktop\MCBEserver1.21.132'
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string] $ServerRoot,
    [switch] $NoBackup,
    [switch] $NoStopCheck
)

$ErrorActionPreference = 'Stop'

function Write-Step([string] $message) { Write-Host "==> $message" -ForegroundColor Cyan }
function Write-Ok([string] $message)   { Write-Host "  ok   $message" -ForegroundColor Green }
function Write-Warn2([string] $message) { Write-Host "  warn $message" -ForegroundColor Yellow }
function Write-Bad([string] $message)  { Write-Host "  FAIL $message" -ForegroundColor Red }

$repo     = Split-Path $PSScriptRoot -Parent
$buildDir = Join-Path $repo 'bin\LitematicaBE'

# ---------------------------------------------------------------- resolve root
Write-Step 'Resolving server root'

if (-not (Test-Path $ServerRoot)) { throw "ServerRoot does not exist: $ServerRoot" }
$ServerRoot = (Resolve-Path $ServerRoot).Path

$launcher = $null
foreach ($candidate in @('bedrock_server_mod.exe', 'bedrock_server.exe')) {
    if (Test-Path (Join-Path $ServerRoot $candidate)) { $launcher = $candidate; break }
}
if ($null -eq $launcher) {
    throw "'$ServerRoot' has neither bedrock_server_mod.exe nor bedrock_server.exe - not a BDS root."
}
Write-Ok "root      : $ServerRoot"
Write-Ok "launcher  : $launcher"

if (Test-Path (Join-Path $ServerRoot 'plugins\LeviLamina\LeviLamina.dll')) {
    Write-Ok 'LeviLamina: present'
} else {
    Write-Warn2 'plugins\LeviLamina\LeviLamina.dll not found - install LeviLamina first.'
}

# ------------------------------------------------------------ running server?
if (-not $NoStopCheck) {
    $running = Get-Process -ErrorAction SilentlyContinue | Where-Object {
        $_.ProcessName -match 'bedrock_server' -or $_.ProcessName -match 'LeviLamina'
    }
    if ($running) {
        $names = ($running | ForEach-Object { $_.ProcessName } | Select-Object -Unique) -join ', '
        Write-Bad "server process is running: $names"
        throw 'Stop the server before deploying (or pass -NoStopCheck).'
    }
    Write-Ok 'server not running'
}

# ---------------------------------------------------------------- sanity check
Write-Step 'Checking build artifacts'

foreach ($required in @('LitematicaBE.dll', 'manifest.json', 'holo_core.dll', 'data\export_map.json',
                         'data\ghost_map_v2.json', 'data\occlusion.json', 'data\java_blockmap\blockmap.json',
                         'data\java_blockmap\state_families.json', 'data\java_blockmap\project_rules.json')) {
    $path = Join-Path $buildDir $required
    if (-not (Test-Path $path)) { throw "Missing build artifact: $path (run 'xmake -y' first)." }
}
Write-Ok "mod       : $buildDir"

$pluginDir = Join-Path $ServerRoot 'plugins\LitematicaBE'
if (-not $NoBackup -and (Test-Path -LiteralPath $pluginDir)) {
    Write-Step 'Backing up existing deployment'
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
    $backupDir = Join-Path $ServerRoot ".deploy-backup\$stamp"
    New-Item -ItemType Directory -Force -Path $backupDir | Out-Null
    Copy-Item -LiteralPath $pluginDir -Destination $backupDir -Recurse
    Write-Ok "backup    : $backupDir"
}

Write-Step 'Deploying plugin'
New-Item -ItemType Directory -Force -Path $pluginDir | Out-Null
Get-ChildItem -LiteralPath $buildDir -Force | Copy-Item -Destination $pluginDir -Recurse -Force
Write-Ok "plugin    : $pluginDir"

# --------------------------------------------------------------- prerequisites
Write-Step 'Checking prerequisites'

$hologramLibDir = Join-Path $ServerRoot 'plugins\HologramLib'
if (Test-Path (Join-Path $hologramLibDir 'HologramLib.dll')) {
    try {
        $manifest = Get-Content (Join-Path $hologramLibDir 'manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
        Write-Ok ("HologramLib {0} (api {1}, abi {2})" -f $manifest.version, $manifest.extraInfo.apiVersionSemver, $manifest.extraInfo.abiStamp)
    } catch {
        Write-Warn2 'HologramLib present, but manifest.json could not be parsed.'
    }
} else {
    Write-Warn2 'HologramLib missing under plugins\HologramLib - /lit probe will report "none".'
}

$bundledCore = Join-Path $ServerRoot 'plugins\LitematicaBE\holo_core.dll'
if (Test-Path $bundledCore) { Write-Ok "batch encoder: $bundledCore" } else { Write-Warn2 'holo_core.dll missing - batch path falls back to per-cell.' }

# ------------------------------------------------------------------ next steps
Write-Host ''
Write-Host 'Next steps' -ForegroundColor Cyan
Write-Host '  1. Start the server. The plugin installs and registers the embedded BP/RP for the active world.'
Write-Host '       [LitematicaBE] LitematicaBE enabled, display path batch-encoder: HologramLib: batch encoder ready'
Write-Host '       [LitematicaBE] command /lit registered (probe / info / load / layer / share)'
Write-Host '  2. In game: /lit probe   -> 4 samples resolve, packetId != 0'
Write-Host '  3. In game: /lit load <file>  -> the projection shows up at your feet (world unchanged)'
Write-Host '  4. In game: /lit share off    -> only you can see the projection you placed'
Write-Host '  5. In game: /lit place        -> really writes the projection into the world (config/place.json gate)'
Write-Host ''
