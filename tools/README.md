# tools — 离线工具链

这里收录构建、发布、部署、数据生成和回归工具。Python 命令 `lit_tools` 需要 Python 3.10+，使用标准库。XLSX 回归的 `check.py` 另需 `openpyxl`。

## 用法

```bash
cd tools
python -m lit_tools version     # Version.h / lip.toml / CHANGELOG 版本一致
python -m lit_tools addon       # BP/RP 版本、identifier 唯一性、贴图引用
python -m lit_tools mapping     # 生成 resources/data/generated/ghost_blocks.json
```

（也可以 `pip install -e .` 后直接用 `lit-tools <command>`。需要 Python ≥ 3.10，无第三方依赖。）

## 命令说明

| 命令 | 检查什么 | 失败意味着 |
|---|---|---|
| `version` | `src/LitematicaBE/Version.h` 的 `kVersion`、`xmake.lua` 的 `modVersion`、`lip.toml` 的 `version`、`CHANGELOG.md` 最新条目标题 | 发版会推出错误的版本号，`lip` 侧、打包出来的 `manifest.json` 与二进制三边不一致 |
| `addon` | BP/RP manifest 版本一致；`blocks/*.json` 的 identifier 唯一且在 `lit:` 下；`material_instances` 引用的贴图都存在于 RP 的 `terrain_texture.json` | 运行期假方块变紫黑格或串块，日志里看不出来 |
| `mapping` | 从 BP 导出识别符与状态定义清单，供本地查阅 | 无法浏览行为包方块清单 |
| `fixture` | 合成 `tests/fixtures/mini.litematic` + `.expected.json` | 解析器回归没有基准（配合 `tools/parse-check/` 使用） |
| `occlusion` | 从 `source/block_names.json` 生成表面剔除用的 `occlusion.json` | 遮挡规则缺失或有误可能导致投影缺块 |
| `exportmap` | 从旧项目的 `BlockMappingRegistry.js` 和内置规则生成 `resources/data/export_map.json`，供 `.litematic` 导出时转换名称和状态键。完整重建需将 `LITEMATICABE_LEGACY` 指向旧项目目录 | 导出时可能缺少名称或状态键对照 |
| `observed` | 把一批 `.mcstructure` 的调色板固化成 `resources/data/source/mcstructure_observed.json`（名字 + 状态 + 格数，不含坐标） | `coverage-v2` 没有回归基准，命中率无从比较 |
| `mapgen-v2` | 生成基岩方块 → ghost 映射表 `resources/data/ghost_map_v2.json` + 缺口工单 `source/ghost_map_v2.missing.json` | 运行期映射缺表；BP 缺口无从得知 |
| `check-v2` | 加载 `ghost_map_v2.json`：`blocks`/换名里写死的 ghost 是否都存在、族 `ghostStates` 的键是否被目标 ghost 声明 | 表里出现不存在的 ghost 或越权状态键，运行期直接写坏方块 |
| `coverage-v2` | 用观测集跑三档命中率（Exact / FamilyFallback / Generic）+ 「补齐 `needsGhost` 后」的影子覆盖 | 改动族谱后无法判断是变好还是变坏 |

`mapping` 把清单写入已被 Git 忽略的 `resources/data/generated/`。V2 生成器直接读取行为包定义。

`mapgen-v2` 从方块名清单、观测集、基岩状态表和行为包生成 `resources/data/ghost_map_v2.json`。产物入库并打包到 `data/`，配套的缺口工单
`source/ghost_map_v2.missing.json` 留在 `source/`。表结构、生成输入与引用位置见[数据文件索引](../resources/data/INDEX-data.md)。

映射表三条命令的固定顺序与预期输出（改了族谱就三个都跑）：

```bash
cd tools
python -m lit_tools mapgen-v2     # 生成运行时表与缺口清单
python -m lit_tools check-v2      # exit 0：写死 ghost 缺失 0、状态键不符 0
python -m lit_tools coverage-v2   # 输出按组合、格数与方块名统计的覆盖率
```

### 内嵌投影包

Windows 构建使用项目已有的 Python 工具链，将 `resources/addon` 内的 BP/RP 压缩并作为 DLL 资源嵌入。两份 manifest 的 `header.version` 应一致；发布更新时必须提高版本，不要复用版本号。

插件在 `load()` 阶段读取配置中的世界名，只在 `worlds/<世界名>/behavior_packs/` 和 `worlds/<世界名>/resource_packs/` 安装或升级投影包。世界内已有相同或更新版本时不覆盖，世界引用采用实际保留的版本；全局包目录和其他 UUID 的引用保持不变。数据表和 `holo_core.dll` 仍按原方式随插件分发。

### 羊毛楼梯投影离线回归

从项目根目录执行（Windows PowerShell 用 `$env:PYTHONPATH = 'tools'` 单独设置环境变量）：

```bash
PYTHONPATH=tools python -B -m lit_tools mapgen-v2
PYTHONPATH=tools python -B -m lit_tools addon
PYTHONPATH=tools python -B -m unittest discover -s tests -p 'test_wool_stairs_ghost.py'
```

16 色 `minecraft:<color>_wool_stairs` 复用现有 `lit:g_<color>_wool_stairs` / `_up`。`upside_down_bit` 兼容 `0`／`1` 和 `false`／`true`，`weirdo_direction` `0/1/2/3` 原样传给整型 `lit:dir`（东／西／南／北）。`minecraft:corner` 原样传给 `lit:corner`，使用 1.1.91 的直梯、内拐和外拐几何。

[原版地形图集](https://github.com/Mojang/bedrock-samples/blob/main/resource_pack/textures/terrain_texture.json) 的 `wool` 是多色路径数组，浅灰路径后缀是 `silver`；它不是 16 个 `<color>_wool` 短名。若试用原版贴图，应先用各色独立的 RP 短名指向已核实的原版路径，验证客户端资源栈解析、资源包优先级和画面后再考虑扩展。[材质渲染文档](https://learn.microsoft.com/en-us/minecraft/creator/documents/customblockrenderlighting?view=minecraft-bedrock-stable) 显示 `alpha_test` 是裁切而非半透明混合，`blend` 也只利用纹理已有的 alpha，不能给不透明贴图自动添加透明度。本次保留原有 `ghost_*` 贴图、材质和 BP/RP 版本；离线校验不等于客户端已通过跨包路径或效果验证。

## 离线回归

[tests/xmake.lua](../tests/xmake.lua) 汇总独立 C++ 测试和写入回归。以下命令从仓库根目录执行。

```powershell
Push-Location tests
xmake f -P . -y -p windows -a x64 -m release
xmake test -P .
Pop-Location

$env:PYTHONPATH = 'tools'
python -B -m unittest discover -s tests
```

下面四个工具可以各自构建。它们通过 [offline-schematic.lua](offline-schematic.lua) 共用蓝图读取代码，各节的命令均从仓库根目录开始。

### parse-check/

`check.py` 用同名的 `.expected.json` 逐格比对 `.litematic` 测例的坐标、方块名和状态。

```bash
cd tools/parse-check
xmake f -P . -y -p windows -a x64 -m release
xmake -P . -y
python check.py
```

### mcstructure-check/

`mcstructure-check/` 验证 `.mcstructure` 的读取，对输入文件打印容器变体与解析摘要。

```bash
cd tools/mcstructure-check
xmake f -P . -y -p windows -a x64 -m release
xmake -P . -y
./build/windows/x64/release/lit_mcstructure_check.exe 'C:/fixtures/sample.mcstructure'
```

认三种容器：`native`（根 `structure` 是 Compound）、`gzip`（整包压缩）、`structure=ByteArray`
（根 `structure` 是压缩字节数组 + `compression: 1`，早期工具链产物）。第三种在只认原生格式的读取器里
会报「缺少 structure」，本工程用来验证兼容分支。详见 [mcstructure-check/README.md](mcstructure-check/README.md)。

### write-check/

`write-check/` 是**写入侧**（`.litematic` / `.mcstructure` 导出）的离线回归工程：把 `NbtTag` /
`NbtWriter` / `LitematicWriter` / `McstructureWriter` 与两个解析器编成一个小 exe，构造合成区域后
「写 → 读 → 逐格比对」。

```bash
cd tools/write-check
xmake f -P . -y -p windows -a x64 -m release
xmake -P . -y
./build/windows/x64/release/lit_write_check.exe
```

覆盖位打包跨 long、litematic（x 最快）与 mcstructure（z 最快）两套索引顺序、大端和小端、gzip 头、
超过 256 项的调色板位宽、1×1 边界以及原生结构保存回读。

### xlsx-check/

`xlsx-check/` 是**材料清单导出**（`/lit material`）的离线回归工程：把
`core/report/XlsxWriter`（OOXML + zip，压缩走 miniz）、`core/report/MaterialCounter`（调色板聚合）
与 `TextEncoding` 编成一个小 exe，先用 C++ 断言聚合口径，再用 openpyxl 把生成的 xlsx 真打开、逐格校验。

```bash
cd tools/xlsx-check
xmake f -P . -y -p windows -a x64 -m release
xmake -P . -y
python check.py            # 需要 openpyxl
```

覆盖：颜色/木种变体分开、朝向与开关不拆行、越界调色板下标不崩、不可放置标记；
zip 必需 part 与 CRC、`[Content_Types].xml` 关系、加粗表头、`#,##0` / `0.00%` 数字格式、
冻结窗格、列宽、中文与 XML 特殊字符往返。详见 [xlsx-check/README.md](xlsx-check/README.md)。

## 构建、发布与部署

`build.ps1` 配置并调用 xmake，产物写入 `bin/LitematicaBE/`。如果当前 MSVC 工具集缺少 ATL，脚本会尝试使用同一 VS 实例中其他工具集的 ATL。日常开发可用 `-Incremental` 跳过配置，改动配置或依赖后可用 `-Reconfigure` 清理配置缓存。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build-release-26.60.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/update.ps1 -ServerRoot 'C:\BDS'
```

发布和更新脚本都调用 `build.ps1`。发布脚本默认把插件、BP/RP、世界包引用示例和安装说明写入 `dist/`，可用 `-OutDir` 改输出目录。更新脚本调用 `deploy.ps1`，部署前需要停止服务端。

## 服务端冒烟检查

- 在指定测试服上执行 `verify-stage-a.ps1 -ServerRoot 'C:\BDS'`，发送控制台命令并记录 `_stage_a_verify.log`。用 `update.ps1 -Verify` 可以在部署后执行同一检查。
- 需要临时世界或批量命令时，使用 [isolated/run.ps1](isolated/README.md)。它可通过 `-Fixture` 导入蓝图，通过 `-CommandsFile` 读取 UTF-8 命令文件。
- 如果控制台重定向不可用，设置 `LITEMATICABE_SELF_TEST='x1 y1 z1 x2 y2 z2 [名字] [格式]'` 后启动测试服，可运行保存和回读自检。
