# Smoke test the piston-ab plugin: boot the test server, run `/litab probe`, stop it.
# ASCII only (Windows PowerShell 5.1 reads BOM-less .ps1 as ANSI).

$ErrorActionPreference = "Stop"

$root = Split-Path $PSScriptRoot -Parent
$serverRoot = Join-Path $root "..\LLBDS-26.60"
$serverRoot = (Resolve-Path $serverRoot).Path
$exe = Join-Path $serverRoot "bedrock_server_mod.exe"
if (-not (Test-Path $exe)) { throw "missing $exe" }

$logFile = Join-Path $root "build-piston-smoke.log"
Remove-Item $logFile -ErrorAction SilentlyContinue

$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $exe
$psi.WorkingDirectory = $serverRoot
$psi.RedirectStandardInput = $true
$psi.RedirectStandardOutput = $true
$psi.RedirectStandardError = $true
$psi.UseShellExecute = $false
$psi.CreateNoWindow = $true

$process = New-Object System.Diagnostics.Process
$process.StartInfo = $psi

$lines = New-Object System.Collections.ArrayList
$sync = New-Object Object

$capture = {
    param($sender, $eventArgs)
    if ($null -ne $eventArgs.Data) {
        [System.Threading.Monitor]::Enter($sync)
        [void]$lines.Add($eventArgs.Data)
        [System.Threading.Monitor]::Exit($sync)
    }
}

$process.add_OutputDataReceived($capture)
$process.add_ErrorDataReceived($capture)

Write-Host "[smoke] starting $exe"
[void]$process.Start()
$process.BeginOutputReadLine()
$process.BeginErrorReadLine()

# Wait for the plugin to load (LeviLamina + world load usually 15-30s; be generous).
$ready = $false
for ($i = 0; $i -lt 60; $i++) {
    Start-Sleep -Seconds 1
    [System.Threading.Monitor]::Enter($sync)
    $snapshot = $lines.ToArray()
    [System.Threading.Monitor]::Exit($sync)
    if ($snapshot -match "piston mapping = StructGen") { $ready = $true; break }
    if ($process.HasExited) { break }
}

Write-Host "[smoke] plugin ready: $ready"

if (-not $process.HasExited) {
    Write-Host "[smoke] running: litab probe"
    $process.StandardInput.WriteLine("litab probe")
    $process.StandardInput.Flush()
    Start-Sleep -Seconds 6

    Write-Host "[smoke] running: litab load piston.litematic"
    $process.StandardInput.WriteLine("litab load piston.litematic")
    $process.StandardInput.Flush()
    Start-Sleep -Seconds 5

    $process.StandardInput.WriteLine("stop")
    $process.StandardInput.Flush()
    Start-Sleep -Seconds 8
}

if (-not $process.HasExited) { $process.Kill() }
Start-Sleep -Seconds 1

[System.Threading.Monitor]::Enter($sync)
$lines.ToArray() | Set-Content -Path $logFile -Encoding UTF8
[System.Threading.Monitor]::Exit($sync)

Write-Host "[smoke] log: $logFile ($($lines.Count) lines)"
Write-Host "[smoke] --- piston / structgen / litab lines ---"
Select-String -Path $logFile -Pattern "piston mapping|StructGen|litab|活塞|piston_arm|LitematicaBE" |
    Select-Object -Last 40 |
    ForEach-Object { $_.Line }
