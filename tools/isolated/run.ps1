# Windows PowerShell 5.1. Every invocation creates a fresh disposable world.
[CmdletBinding()]
param(
    [ValidateRange(1024, 65535)][int]$Port = 29142,
    [ValidateRange(1024, 65535)][int]$PortV6 = 29143,
    [ValidateRange(10, 300)][int]$ReadySeconds = 60,
    [ValidateRange(1, 30)][int]$CommandSeconds = 2,
    [string]$CommandsFile,
    [string]$SourceRoot,
    [string]$RuntimeData,
    [string]$RunsRoot,
    [string]$PluginDll,
    [string]$StateFamilies,
    [switch]$SeedPacks,
    [string[]]$Fixture = @()
)
$ErrorActionPreference = 'Stop'
$project = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
# The production runtime may live next to the project (LLBDS-26.60) or be given by -SourceRoot.
# This file must stay ASCII-only: Windows PowerShell 5.1 reads BOM-less .ps1 as ANSI.
if (!$SourceRoot) {
    $sibling = Join-Path (Split-Path $project -Parent) 'LLBDS-26.60'
    if (Test-Path (Join-Path $sibling 'bedrock_server_mod.exe')) {
        $SourceRoot = $sibling
    } else {
        $SourceRoot = Split-Path (Split-Path $project -Parent) -Parent
    }
}
$sourceRoot = [IO.Path]::GetFullPath($SourceRoot)
if (!$RuntimeData) { $RuntimeData = Join-Path $sourceRoot 'bedrock_runtime_data' }
$release = Join-Path $project 'build\windows\x64\release'
$bin = Join-Path $project 'bin\LitematicaBE'
$runs = if ($RunsRoot) { [IO.Path]::GetFullPath($RunsRoot) } else { 'D:\LitematicaBE-isolated-roundtrip' }
if ([IO.Path]::GetPathRoot($runs) -ne 'D:\') { throw 'Isolated runs must be on D:.' }
$runName = (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + "-runner-$PID"
$run = Join-Path $runs $runName

function Assert-PlainPath([string]$Path) {
    $full = [IO.Path]::GetFullPath($Path)
    while ($full) {
        if ([IO.File]::Exists($full) -or [IO.Directory]::Exists($full) -or (Test-Path -LiteralPath $full)) {
            if ([IO.File]::GetAttributes($full) -band [IO.FileAttributes]::ReparsePoint) {
                throw "Reparse point rejected: $full"
            }
        }
        $full = [IO.Path]::GetDirectoryName($full)
    }
}

function Copy-PlainFile([string]$From, [string]$To) {
    Assert-PlainPath $From
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($To))
    [IO.File]::Copy($From, $To, $false)
}

function Copy-PlainTree([string]$From, [string]$To) {
    Assert-PlainPath $From
    [void][IO.Directory]::CreateDirectory($To)
    foreach ($item in Get-ChildItem -LiteralPath $From -Force) {
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Reparse point rejected: $($item.FullName)"
        }
        $dest = Join-Path $To $item.Name
        if ($item.PSIsContainer) { Copy-PlainTree $item.FullName $dest }
        else { [IO.File]::Copy($item.FullName, $dest, $false) }
    }
}

function Get-BdsSnapshot {
    @(Get-Process -Name 'bedrock_server*' -ErrorAction SilentlyContinue | ForEach-Object {
        '{0} {1}' -f $_.Id, $_.Path
    })
}

function Assert-Ports {
    $productionPorts = @(19132, 19133)
    $productionProperties = Join-Path $sourceRoot 'server.properties'
    foreach ($row in Get-Content -LiteralPath $productionProperties) {
        if ($row -match '^\s*server-port(?:v6)?\s*=\s*(\d+)') { $productionPorts += [int]$Matches[1] }
    }
    if ($Port -eq $PortV6 -or $Port -in $productionPorts -or $PortV6 -in $productionPorts) {
        throw 'Ports must be distinct and must not match production or BDS defaults.'
    }
    $listeners = netstat.exe -ano
    if ($LASTEXITCODE -ne 0) { throw 'Unable to read UDP port state.' }
    if ($listeners -match "^\s*UDP\s+\S+:(?:$Port|$PortV6)\s") {
        throw "Isolated UDP port is occupied: $Port or $PortV6"
    }
}

function Stage-Runtime {
    foreach ($name in 'bedrock_server_mod.exe', 'PreLoader.dll', 'profanity_filter.wlist') {
        Copy-PlainFile (Join-Path $sourceRoot $name) (Join-Path $run $name)
    }
    Copy-PlainFile (Resolve-Path -LiteralPath $RuntimeData).ProviderPath (Join-Path $run 'bedrock_runtime_data')
    Copy-PlainTree (Join-Path $sourceRoot 'definitions') (Join-Path $run 'definitions')
    Copy-PlainFile (Join-Path $sourceRoot 'data\bootstrap.json') (Join-Path $run 'data\bootstrap.json')
    foreach ($name in 'behavior_packs', 'resource_packs') {
        $packRoot = Join-Path $sourceRoot $name
        Assert-PlainPath $packRoot
        foreach ($pack in Get-ChildItem -LiteralPath $packRoot -Directory) {
            if ($pack.Name -match '^(vanilla(?:_base|_\d+\.\d+(?:\.\d+)?)?|chemistry(?:_\d+\.\d+\.\d+)?|editor|experimental_[a-z0-9_]+|server_(?:editor_|ui_)?library)$') {
                Copy-PlainTree $pack.FullName (Join-Path (Join-Path $run $name) $pack.Name)
            }
        }
    }
    foreach ($file in 'LeviLamina\LeviLamina.dll', 'LeviLamina\manifest.json', 'HologramLib\HologramLib.dll', 'HologramLib\manifest.json') {
        $relative = "mods\$file"
        Copy-PlainFile (Join-Path $sourceRoot $relative) (Join-Path $run $relative)
    }
    Copy-PlainTree (Join-Path $sourceRoot 'mods\LeviLamina\lang') (Join-Path $run 'mods\LeviLamina\lang')

    $plugin = Join-Path $run 'mods\LitematicaBE'
    $entry = Join-Path $release 'LitematicaBE.dll'
    if ($PluginDll) { $entry = (Resolve-Path -LiteralPath $PluginDll).ProviderPath }
    Copy-PlainFile $entry (Join-Path $plugin 'LitematicaBE.dll')
    Copy-PlainFile (Join-Path $release 'holo_core.dll') (Join-Path $plugin 'holo_core.dll')
    Copy-PlainFile (Join-Path $bin 'manifest.json') (Join-Path $plugin 'manifest.json')
    $data = Join-Path $plugin 'data'
    if (!$StateFamilies) { Copy-PlainTree (Join-Path $bin 'data') $data }
    else {
        foreach ($file in 'export_map.json','ghost_map_v2.json','occlusion.json') {
            Copy-PlainFile (Join-Path (Join-Path $bin 'data') $file) (Join-Path $data $file)
        }
        foreach ($file in 'blockmap.json','project_rules.json') {
            Copy-PlainFile (Join-Path (Join-Path $bin 'data\java_blockmap') $file) (Join-Path (Join-Path $data 'java_blockmap') $file)
        }
        Copy-PlainFile (Resolve-Path -LiteralPath $StateFamilies).ProviderPath (Join-Path $data 'java_blockmap\state_families.json')
    }
    foreach ($file in $Fixture) {
        $resolved = (Resolve-Path -LiteralPath $file).ProviderPath
        if ([IO.Path]::GetExtension($resolved) -ne '.litematic') { throw "Not a .litematic fixture: $resolved" }
        Copy-PlainFile $resolved (Join-Path (Join-Path $plugin 'schematics') ([IO.Path]::GetFileName($resolved)))
    }
}

function Stage-ProjectionPacks {
    $zipPath = Join-Path $project 'build\embedded\projection_packs.zip'
    Assert-PlainPath $zipPath
    $world = Join-Path $run "worlds\isolated-$runName"
    [void][IO.Directory]::CreateDirectory($world)
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        foreach ($entry in $zip.Entries) {
            if ($entry.FullName -notmatch '^(behavior_packs/LitematicaBE_BP|resource_packs/LitematicaBE_RP)/[a-zA-Z0-9_./-]+$' -or $entry.FullName -match '(?:^|/)\.\.?(/|$)') {
                throw "Unexpected projection archive entry: $($entry.FullName)"
            }
            if (!$entry.Name) { continue }
            $target = Join-Path $world $entry.FullName.Replace('/', '\')
            [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target))
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $target, $false)
        }
    } finally { $zip.Dispose() }
    foreach ($pack in @(@('behavior','LitematicaBE_BP'), @('resource','LitematicaBE_RP'))) {
        $manifest = Join-Path $world "$($pack[0])_packs\$($pack[1])\manifest.json"
        $header = (Get-Content -LiteralPath $manifest -Raw -Encoding UTF8 | ConvertFrom-Json).header
        ConvertTo-Json -InputObject @(@{pack_id = $header.uuid; version = @($header.version)}) -Depth 4 |
            Set-Content -LiteralPath (Join-Path $world "world_$($pack[0])_packs.json") -Encoding ASCII
    }
}

function Write-LocalConfig {
    @"
server-name=LitematicaBE isolated test
server-port=$Port
server-portv6=$PortV6
level-name=isolated-$runName
level-seed=2606006
level-type=FLAT
gamemode=creative
allow-cheats=true
allow-list=true
online-mode=true
max-players=1
enable-lan-visibility=false
view-distance=5
tick-distance=4
emit-server-telemetry=false
"@ | Set-Content -LiteralPath (Join-Path $run 'server.properties') -Encoding ASCII
    $pluginConfig = Join-Path $run 'mods\LitematicaBE\config'
    [void][IO.Directory]::CreateDirectory($pluginConfig)
    '{"enabled":false,"bind":"127.0.0.1","port":8686,"token":"disabled-isolated-test","maxSizeMb":64}' |
        Set-Content -LiteralPath (Join-Path $pluginConfig 'upload.json') -Encoding ASCII
    foreach ($name in 'permissions.json', 'allowlist.json') {
        '[]' | Set-Content -LiteralPath (Join-Path $run $name) -Encoding ASCII
    }
    $preloader = Join-Path $sourceRoot 'PreLoaderConfig.json'
    Assert-PlainPath $preloader
    $preConfig = Get-Content -LiteralPath $preloader -Raw | ConvertFrom-Json
    if ($preConfig.logPath -ne './logs/' -or $preConfig.modsPath -ne './mods/') {
        throw 'PreLoader config must point only at its local logs and mods.'
    }
    Copy-PlainFile $preloader (Join-Path $run 'PreLoaderConfig.json')
    $config = Join-Path $run 'mods\LeviLamina\config'
    [void][IO.Directory]::CreateDirectory($config)
    $loaderConfigFile = Join-Path $sourceRoot 'mods\LeviLamina\config\config.json'
    Assert-PlainPath $loaderConfigFile
    $loaderConfig = Get-Content -LiteralPath $loaderConfigFile -Raw | ConvertFrom-Json
    $loaderConfig.language = 'en_US'
    $loaderConfig.modules.crashLogger.enabled = $false
    $loaderConfig.modules.crashLogger.uploadToSentry = $false
    $loaderConfig.targeted.checkRunningBDS = $false
    $loaderConfig.targeted.enableStatistics = $false
    $loaderConfig.targeted.preserveInputLine = $false
    $loaderConfig.targeted.netherNetPatch.enable = $false
    $loaderConfig | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath (Join-Path $config 'config.json') -Encoding ASCII
}

Assert-PlainPath $runs
# Full runtime copies are sizable. Refuse to stage when headroom is low.
$drive = New-Object System.IO.DriveInfo ([IO.Path]::GetPathRoot([IO.Path]::GetFullPath($runs)))
if ($drive.AvailableFreeSpace -lt 10GB) {
    throw "Less than 10 GiB free on $($drive.Name); select another drive with -RunsRoot. No runtime staged."
}
Assert-Ports
[void][IO.Directory]::CreateDirectory($runs)
New-Item -ItemType Directory -Path $run | Out-Null
Write-Host "Runtime: $run"
Stage-Runtime
Write-LocalConfig
if ($SeedPacks) { Stage-ProjectionPacks }

$commands = @('list', 'list', 'help lit') # First line can be prefixed by the host pipe's UTF-8 BOM.
if ($CommandsFile) { $commands += @(Get-Content -LiteralPath $CommandsFile -Encoding UTF8) }
[ordered]@{
    runtime = $run; started = (Get-Date).ToString('o'); ports = @($Port, $PortV6)
    preexistingBds = @(Get-BdsSnapshot)
    hashes = @(Get-FileHash -Algorithm SHA256 -LiteralPath @(
        (Join-Path $run 'bedrock_server_mod.exe'),
        (Join-Path $run 'PreLoader.dll'),
        (Join-Path $run 'mods\LeviLamina\LeviLamina.dll'),
        (Join-Path $run 'mods\HologramLib\HologramLib.dll'),
        (Join-Path $run 'mods\LitematicaBE\LitematicaBE.dll'),
        (Join-Path $run 'mods\LitematicaBE\holo_core.dll')
    ))
    commands = $commands
} | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $run 'run-inputs.json') -Encoding UTF8
Assert-Ports

$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = Join-Path $run 'bedrock_server_mod.exe'
$psi.WorkingDirectory = $run
$psi.RedirectStandardInput = $true
$psi.RedirectStandardOutput = $true
$psi.RedirectStandardError = $true
$psi.StandardOutputEncoding = [Text.Encoding]::UTF8
$psi.StandardErrorEncoding = [Text.Encoding]::UTF8
$psi.UseShellExecute = $false
$psi.CreateNoWindow = $false
$log = Join-Path $run 'console.log'
$stdout = New-Object IO.StreamWriter($log, $false, [Text.Encoding]::UTF8)
$stdout.AutoFlush = $true
$proc = $null
$script:lineTask = $null
$script:startup = $false
$script:pluginReady = $false
$script:shutdownLine = $false
$script:consoleList = $false
$script:consoleLit = $false
$loaderLog = Join-Path $run 'logs\latest.log'

function Update-Markers([string]$Line) {
    if ($Line -match 'Server started(?:\.| in)') { $script:startup = $true }
    if ($Line -match 'Java block mapping loaded|piston mapping = StructGen') { $script:pluginReady = $true }
    if ($Line -match 'Server stop requested|Stopping server|Quit correctly') { $script:shutdownLine = $true }
    if ($Line -match 'There are \d+/\d+ players online') { $script:consoleList = $true }
    if ($Line -match '(?:^|\]\s*)(?:- /)?lit(?:\s|:|$)') { $script:consoleLit = $true }
}

function Pump-Console {
    while ($script:lineTask -and $script:lineTask.IsCompleted) {
        $line = $script:lineTask.GetAwaiter().GetResult()
        if ($null -eq $line) { $script:lineTask = $null; break }
        $stdout.WriteLine($line)
        Update-Markers ($line -replace '\x1b\[[0-9;]*m', '')
        $script:lineTask = $proc.StandardOutput.ReadLineAsync()
    }
}

function Send-Console([string]$Command) {
    if ($proc.HasExited) { throw "BDS exited before console command: $Command" }
    $stdout.WriteLine('[runner] {0:o} > {1}', (Get-Date), $Command)
    $inputWriter.WriteLine($Command)
    $inputWriter.Flush()
}

function Wait-Console([int]$Seconds, [scriptblock]$Until) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    do {
        Pump-Console
        if ((Test-Path -LiteralPath $loaderLog) -and !($startup -and $pluginReady -and $consoleList -and $consoleLit -and $shutdownLine)) {
            $reader = $null
            try {
                $stream = [IO.File]::Open($loaderLog, 'Open', 'Read', 'ReadWrite, Delete')
                $reader = New-Object IO.StreamReader($stream, [Text.Encoding]::UTF8)
                while (!$reader.EndOfStream) { Update-Markers ($reader.ReadLine()) }
            } catch {
                if ($_.Exception.GetBaseException() -isnot [IO.IOException]) { throw }
            } finally {
                if ($reader) { $reader.Dispose() }
            }
        }
        if (& $Until) { return }
        Start-Sleep -Milliseconds 100
    } while ($clock.Elapsed.TotalSeconds -lt $Seconds)
}

$stopSent = $false
$forcedStop = $false
try {
    $proc = [Diagnostics.Process]::Start($psi)
    $stdout.WriteLine('[runner] isolated PID {0}', $proc.Id)
    Write-Host "Isolated BDS PID: $($proc.Id)"
    $script:lineTask = $proc.StandardOutput.ReadLineAsync()
    $errTask = $proc.StandardError.ReadToEndAsync()
    $inputWriter = New-Object IO.StreamWriter($proc.StandardInput.BaseStream, (New-Object Text.UTF8Encoding($false)))
    $inputWriter.AutoFlush = $true

    Wait-Console $ReadySeconds { ($startup -and $pluginReady) -or $proc.HasExited }
    if (-not ($startup -and $pluginReady) -or $proc.HasExited) { throw "BDS/plugin did not reach ready state; see $log" }
    foreach ($line in $commands) {
        $line = $line.Trim()
        if (!$line) { continue }
        if ($line -match '^#\s*wait\s+(\d{1,3})\s*$') {
            Wait-Console ([int]$Matches[1]) { $proc.HasExited }
            continue
        }
        if ($line.StartsWith('#')) { continue }
        if ($line -match '^/?stop(?:\s|$)') { throw 'Do not supply stop: the runner owns shutdown.' }
        Send-Console $line
        Wait-Console $CommandSeconds { $proc.HasExited }
    }
    if (!( $consoleList -and $consoleLit )) { throw "Expected list/help lit output missing; see $log" }
} finally {
    if ($proc) {
        try {
            if (!$proc.HasExited) {
                try { Send-Console 'stop'; $stopSent = $true }
                finally { Wait-Console 35 { $proc.HasExited } }
            }
        } finally {
            if (!$proc.HasExited) {
                $forcedStop = $true
                $stdout.WriteLine('[runner] graceful stop timed out; terminating owned PID only')
                $proc.Kill()
                [void]$proc.WaitForExit(5000)
            }
            if ($proc.HasExited) {
                Wait-Console 5 { $null -eq $script:lineTask }
                if ($errTask.Wait(5000)) { $errTask.Result | Set-Content (Join-Path $run 'stderr.log') -Encoding UTF8 }
                [ordered]@{
                    ended = (Get-Date).ToString('o'); pid = $proc.Id; exitCode = $proc.ExitCode
                    bdsReady = $startup; pluginReady = $pluginReady; consoleList = $consoleList
                    consoleLit = $consoleLit; stopSent = $stopSent; shutdownLine = $shutdownLine
                    forcedStop = $forcedStop; remainingBds = @(Get-BdsSnapshot)
                } | ConvertTo-Json -Depth 3 | Set-Content (Join-Path $run 'run-result.json') -Encoding UTF8
            }
        }
    }
    $stdout.Dispose()
}
if (!$stopSent -or $forcedStop -or !$shutdownLine -or $proc.ExitCode -ne 0) {
    throw "BDS did not stop gracefully with exit 0; see $log"
}
# Only delete the replaceable inputs in this invocation's fresh run directory.
$runtimeCopies = @('bedrock_server_mod.exe', 'PreLoader.dll', 'bedrock_runtime_data',
                   'profanity_filter.wlist', 'definitions', 'behavior_packs', 'resource_packs')
Assert-PlainPath $run
foreach ($name in $runtimeCopies) {
    $path = Join-Path $run $name
    if (!(Test-Path -LiteralPath $path)) { continue }
    Assert-PlainPath $path
    if (Test-Path -LiteralPath $path -PathType Container) {
        if (Get-ChildItem -LiteralPath $path -Recurse -Force |
            Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint } |
            Select-Object -First 1) {
            throw "Runtime cleanup refused a reparse point under $path"
        }
    }
    Remove-Item -LiteralPath $path -Recurse -Force
}
Write-Host "Smoke passed, graceful exit 0; discarded runtime copies. Log: $log"
