# LitematicaBE 数据文件索引

源码数据集中在 [`resources/data/`](../resources/data/)。[xmake 的打包规则](../xmake.lua#L215) 将以下六份运行时表复制到 `bin/LitematicaBE/data/`。生成输入和报告存放在 `source/`，由离线工具读取。

## 运行时表

| 文件 | 结构 | 用途与引用点 |
| --- | --- | --- |
| [`ghost_map_v2.json`](../resources/data/ghost_map_v2.json) | Schema 2。顶层有 `default`、`direct`、`families`、`blocks`、`global`、`nameOverrides`、`ghostAttrs`，以及缺口和统计字段。族条目以 `match`、`material`、`variants` 和 `ghostStates` 描述匹配和变体。 | 将基岩方块名和状态转成虚影 ID 与属性。由 [`mapgen_v2.write`](../tools/lit_tools/mapgen_v2.py#L1293) 构建，[`GhostMap::load`](../src/LitematicaBE/mapping/GhostMap.cpp#L244) 加载，[`ProjectionMapping.cpp`](../src/LitematicaBE/mapping/ProjectionMapping.cpp#L158) 在投影时查询。`.litematic` 导入先走 Java → 基岩映射。 |
| [`export_map.json`](../resources/data/export_map.json) | Schema 1。`blocks` 按基岩短名索引。`java` 是可选的 Java 目标 ID，`states` 将基岩状态键映射到 Java 属性名。 | 导出 `.litematic` 时由 [`BedrockToJava::load`](../src/LitematicaBE/mapping/BedrockToJava.cpp#L283) 加载，[保存服务](../src/LitematicaBE/core/save/SaveService.cpp#L612) 调用转换器。省略 `java` 时使用同名回退，状态值转换由 C++ 处理。[导出表生成器](../tools/lit_tools/exportmap.py) 可从旧项目映射生成快照。 |
| [`occlusion.json`](../resources/data/occlusion.json) | Schema 1。`defaultOccludes` 是默认判定，`patterns.suffixes` 和 `patterns.contains` 定义模式，`transparent` 是模式之外的精确例外名单。 | 投影中的表面剔除用它判断邻居是否遮挡。[`OcclusionTable::load`](../src/LitematicaBE/core/schematic/OcclusionTable.cpp#L33) 读取，[投影加载](../src/LitematicaBE/ghost/ProjectionSessionLoad.cpp#L77) 查询。由 [`occlusion.build`](../tools/lit_tools/occlusion.py#L180) 生成。 |
| [`java_blockmap/blockmap.json`](../resources/data/java_blockmap/blockmap.json) | Version 1。`nameMap` 将 Java 方块 ID 映射到基岩 ID。`filter`、`connectors` 和 `drop` 声明过滤或丢弃项。`states` 保存状态族之外的旧式特例。 | [`JavaBlockMap::load`](../src/LitematicaBE/mapping/JavaBlockMap.cpp#L216) 加载，与下面两张表共同服务 [`.litematic` 投影](../src/LitematicaBE/ghost/ProjectionSessionLoad.cpp#L100) 和 [放置目标解析](../src/LitematicaBE/mapping/PlaceResolve.cpp#L36)。 |
| [`java_blockmap/state_families.json`](../resources/data/java_blockmap/state_families.json) | Version 1。`families` 按 `match` 匹配方块名，`java` 描述源状态转换，部分族用 `add` 或 `doubleName`。顶层 `global` 是通用规则，`nameOverrides` 保存双半砖目标名。 | [`JavaBlockMap::loadFamily`](../src/LitematicaBE/mapping/JavaBlockMap.cpp#L150) 应用族规则。楼梯族 `schema.minecraft:corner.domain` 供 [楼梯模型回归](../tests/test_stair_corners.py#L85) 校验。 |
| [`java_blockmap/project_rules.json`](../resources/data/java_blockmap/project_rules.json) | Schema 1。`aliases` 是输入别名，`extraLayers` 是附加层规则，`families` 是按模式应用的覆写，`blocks` 是精确方块规则。可用字段包括 `name`、`states`、`set`、`variants`、`combine` 和 `bitSet`。 | [`JavaBlockMap::loadProjectRules`](../src/LitematicaBE/mapping/JavaBlockMap.cpp#L167) 应用项目规则。`blocks` 中的 `{}` 可注册同名输入，例如 `minecraft:unlit_redstone_torch`。 |

## 离线输入与报告

| 文件 | 结构 | 用途与引用点 |
| --- | --- | --- |
| [`source/block_names.json`](../resources/data/source/block_names.json) | `names` 是方块 ID 数组，`bedrockAliases` 是 V2 需要的补充别名。 | [`mapgen_v2.load_names`](../tools/lit_tools/mapgen_v2.py#L930) 合并两组名称，[遮挡表生成器](../tools/lit_tools/occlusion.py#L175) 用 `names` 枚举候选。 |
| [`source/bedrock_states.json`](../resources/data/source/bedrock_states.json) | `version` 与 `stateKeys`。后者将基岩方块 ID 映射到状态键数组。 | 向 [`mapgen_v2.load_names`](../tools/lit_tools/mapgen_v2.py#L930) 补充实测样本之外的已知状态键。 |
| [`source/mcstructure_observed.json`](../resources/data/source/mcstructure_observed.json) | Schema 1。`files` 保留每个样本文件的记录，`combos` 各行依次为方块 ID、状态对象和格数。`skipped` 在生成时有跳过项才出现。 | 由 [`observed.collect`](../tools/lit_tools/observed.py#L44) 汇总样本调色板，用于 [V2 缺口分析](../tools/lit_tools/mapgen_v2.py#L1300) 和 [覆盖统计](../tools/lit_tools/coverage_v2.py#L72)。 |
| [`source/ghost_map_v2.missing.json`](../resources/data/source/ghost_map_v2.missing.json) | Schema 2。`byFamily` 按方块族索引，`needsGhost` 列出缺少的目标 ID、状态键与观测频次，`needsFeature` 列出缺失的状态表达能力。 | [`mapgen_v2.write`](../tools/lit_tools/mapgen_v2.py#L1355) 同步生成，供补行为包模型和核对缺口。覆盖工具用的是运行时表中的对应缺口字段。 |
| `source/coverage_v2.json` | 本地报告。`combos`、`cells`、`byCombo`、`byCells`、`byFamily`、`genericTop` 和 `projected` 等字段。 | [`coverage_v2.run`](../tools/lit_tools/coverage_v2.py#L72) 用当前映射表和观测集生成，`projected` 模拟缺失虚影全部补齐后的覆盖率。 |
| `generated/ghost_blocks.json` | 可选本地清单。`blocks` 各项包含行为包方块的 `identifier`、`file` 和 `states`。 | [`lit_tools mapping`](../tools/lit_tools/mapping.py) 生成，供查看行为包方块。V2 生成器直接读取行为包定义。 |

## 维护与校验

在项目根目录的 PowerShell 中运行。

```powershell
$env:PYTHONPATH = 'tools'
python -B -m lit_tools mapgen-v2
python -B -m lit_tools check-v2
python -B -m lit_tools coverage-v2 --json resources/data/source/coverage_v2.json --top 8
python -B -m lit_tools occlusion
python -B -m unittest discover -s tests -p 'test_*.py'
```

导出表使用 `python -B -m lit_tools exportmap` 重建。完整重建依赖 `LITEMATICABE_LEGACY` 指向包含 `src/mappings/BlockMappingRegistry.js` 的旧项目目录。
