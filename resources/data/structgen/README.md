# PistonAB 运行期映射表来源

基线为 [Cascatelle/StructGen v1.0.1](https://github.com/Cascatelle/StructGen/releases/tag/v1.0.1)，源码提交 `827c4aa678011470653ec999517527179f00641f`。`bedrock_states.json` 和 `j2b_states.json` 未改。其余两表保留以下本地覆盖：

- `blockmap.json`：16 种 `*_wool_stairs` 同名注册；`minecraft:piston_head` 映射为 `minecraft:piston_arm_collision`。
- `state_families.json`：`piston` 族的六面朝向与状态筛选；`hopper` 的出料方向和锁定状态；熔炉、高炉、烟熏炉的基岩四向。炉火是独立的 `lit_*` 标识，由插件适配并在 Java 导出时还原为 `lit` 属性。

构建前的 `tools/structgen/prepare_sdk.py` 核对配套发布数据的 SHA-256，并逐项比对发布基线加上述覆盖与本目录数据；不要盲目从 `mods/StructGen` 的工作树复制数据覆盖此目录。覆盖不改变原始 SDK，也不改变 `bedrock_states.json` 的实测判据。
