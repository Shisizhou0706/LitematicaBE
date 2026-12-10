# 构建 LitematicaBE 26.60 线完整发布包
#
# 产物结构（解压到服务端根即可）：
#   mods/LitematicaBE/           插件 DLL + holo_core + data + manifest
#   behavior_packs/LitematicaBE_BP/
#   resource_packs/LitematicaBE_RP/
#   world_behavior_packs.example.json / world_resource_packs.example.json
#   INSTALL.md
#
# 用法：
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\build-release-26.60.ps1
#   ... -Reconfigure      # 改了 xmake.lua 后强制重配
#   ... -OutDir dist      # 产物目录（默认 dist）

param(
    [switch] $Reconfigure,
    [string] $OutDir = 'dist',
    [string] $LeviLaminaVersion = '26.60.0'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

function Step([string] $text) { Write-Host "`n=== $text ===" -ForegroundColor Cyan }
function Ok([string] $text)   { Write-Host "  [ok] $text" -ForegroundColor Green }
function Warn2([string] $text){ Write-Host "  [warn] $text" -ForegroundColor Yellow }

Step '前置检查'

$xmake = Get-Command xmake -ErrorAction SilentlyContinue
if (-not $xmake) { throw 'xmake 不在 PATH 上' }
Ok "xmake $((& xmake --version | Select-String -Pattern '^xmake').Line)"

foreach ($p in @(
    'hologramlib\include\hologramlib\HologramLib.h',
    'hologramlib\lib\HologramLib.lib',
    'hologramlib\holo_core.dll'
)) {
    if (-not (Test-Path $p)) { throw "缺少前置：$p（见 docs/upgrade-26.60.md §10.1）" }
}
Ok 'hologramlib/ 前置齐备'

$proto = Join-Path $root '..\.llsdk\endstone-proto\install'
if (Test-Path $proto) {
    Ok "协议库：$proto"
} else {
    Warn2 '协议库缺失（..\.llsdk\endstone-proto\install）—— 174 拦截 POC 会被编成空实现'
}

Step '构建'
$incremental = -not $Reconfigure -and -not $PSBoundParameters.ContainsKey('LeviLaminaVersion') -and (Test-Path '.xmake')
& (Join-Path $PSScriptRoot 'build.ps1') -Reconfigure:$Reconfigure -Incremental:$incremental -LeviLaminaVersion $LeviLaminaVersion
Ok '构建完成'

Step '版本真源校验'
Push-Location (Join-Path $root 'tools'); & python -B -m lit_tools version; $vrc = $LASTEXITCODE; Pop-Location; $rc = $vrc
if ($rc -ne 0) { Warn2 'Version.h / lip.toml / xmake.lua / CHANGELOG 不一致' }
else { Ok '四处版本一致' }

Push-Location (Join-Path $root 'tools'); & python -B -m lit_tools addon; $arc = $LASTEXITCODE; Pop-Location
if ($arc -ne 0) { Warn2 'BP/RP 清单校验未通过' }
else { Ok 'BP/RP 清单校验通过' }

Step '组装发布包'

$version = (Select-String -Path 'src/LitematicaBE/Version.h' -Pattern 'kVersion\s*=\s*"([^"]+)"').Matches[0].Groups[1].Value
$stageName = "LitematicaBE-$version-26.60-win-x64"
$stage = Join-Path $OutDir $stageName
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

$pluginDst = Join-Path $stage 'mods\LitematicaBE'
New-Item -ItemType Directory -Force -Path $pluginDst | Out-Null

# 插件本体：DLL / PDB / holo_core / manifest / data
Copy-Item 'bin\LitematicaBE\*' $pluginDst -Recurse -Force
Ok "插件 -> mods/LitematicaBE（$((Get-ChildItem $pluginDst -Recurse -File | Measure-Object).Count) 个文件）"

$behaviorDst = Join-Path $stage 'behavior_packs'
$resourceDst = Join-Path $stage 'resource_packs'
New-Item -ItemType Directory -Path $behaviorDst, $resourceDst | Out-Null
Copy-Item 'resources\addon\LitematicaBE_BP' $behaviorDst -Recurse -Force
Copy-Item 'resources\addon\LitematicaBE_RP' $resourceDst -Recurse -Force
Ok 'BP/RP 已打包'

# 世界包引用示例（用 BP/RP 的真实 uuid/version）
$bpManifest = [System.IO.File]::ReadAllText((Join-Path $root 'resources\addon\LitematicaBE_BP\manifest.json'), [System.Text.Encoding]::UTF8) | ConvertFrom-Json
$rpManifest = [System.IO.File]::ReadAllText((Join-Path $root 'resources\addon\LitematicaBE_RP\manifest.json'), [System.Text.Encoding]::UTF8) | ConvertFrom-Json
ConvertTo-Json -InputObject @(@{ pack_id = $bpManifest.header.uuid; version = $bpManifest.header.version }) |
    Set-Content (Join-Path $stage 'world_behavior_packs.example.json') -Encoding UTF8
ConvertTo-Json -InputObject @(@{ pack_id = $rpManifest.header.uuid; version = $rpManifest.header.version }) |
    Set-Content (Join-Path $stage 'world_resource_packs.example.json') -Encoding UTF8
Ok '世界包引用示例已生成'

@"
# LitematicaBE $version（BDS 26.60 线）

## 服务端要求
- Minecraft Bedrock Dedicated Server 1.26.60.x
- LeviLamina 26.60.x（mods/LeviLamina）
- HologramLib 26.60.8（mods/HologramLib，含 holo_core.dll）

## 安装
1. 把 `mods/LitematicaBE` 放到服务端 `mods/` 下；
2. 把 `behavior_packs/LitematicaBE_BP`、`resource_packs/LitematicaBE_RP` 放到服务端对应目录；
3. 把 `world_behavior_packs.example.json` / `world_resource_packs.example.json` 的内容
   复制到 `worlds/<世界名>/world_behavior_packs.json` 与 `world_resource_packs.json`
   （已有内容时**合并数组**，不要覆盖）；
4. 重启服务端。

## 验证
- 启动日志出现 `display path batch-encoder`
- `/lit probe`：通道 batch-encoder、`lit:g_*` 能解析出 runtime id
- `/lit list` / `/lit load <file>` 正常

## 注意
- 本包为 26.60 适配开发版，含 174 子区块拦截 POC（见 docs/upgrade-26.60.md §12）。
- 纯数字文件名请带扩展名（`111` 不可用，用 `111.litematic`）。
"@ | Set-Content (Join-Path $stage 'INSTALL.md') -Encoding UTF8

$zip = Join-Path $OutDir "$stageName.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -CompressionLevel Optimal

Ok "zip -> $zip（$([math]::Round((Get-Item $zip).Length / 1MB, 2)) MB）"

Step '完成'
Write-Host "  产物目录：$stage"
Write-Host "  发布包  ：$zip"
