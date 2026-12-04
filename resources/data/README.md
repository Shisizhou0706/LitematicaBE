# resources/data

运行期数据表目录。**这里的文件不手写**，由 `tools/` 的离线工具链生成或校验，避免「文档/表/代码」三份漂移。

| 文件 | 生成者 | 用途 |
|---|---|---|
| `generated/ghost_blocks.json` | `python -m lit_tools mapping` | 从 BP 枚举出的假方块清单（identifier + 状态定义），C++ 侧映射层的输入 |
| `ghost_map_v2.json` | `python -m lit_tools mapgen-v2` | **现行** `.mcstructure` → ghost 映射表（schema 2），见 `docs/ghost-mapping-v2-table.md` |
| `ghost_map.json` | `python -m lit_tools mapgen` | v1 映射表（schema 1），M4 归档前保留，不再扩写 |
| `occlusion.json` | `python -m lit_tools occlusion` | 表面剔除用的遮挡白名单 |
| `export_map.json` | `python -m lit_tools exportmap` | 导出 `.litematic` 时的基岩 → Java 反查表 |
| `structgen/blockmap/*.json` | 迁移自 structgen 工具 | 基岩/Java 状态域与状态族骨架，供映射表生成时引用 |

## source/ —— 编辑期数据

`source/` 下的文件**不进打包目录**（`xmake` 只拷 `resources/data/*.json`），只用于生成与回归：

| 文件 | 生成者 | 用途 |
|---|---|---|
| `ghost_index.json` | 手工迁移（v1） | v1 运行期索引，`mapgen` 的输入 |
| `mcstructure_observed.json` | `python -m lit_tools observed --dir <样本>` | 33 个真实 `.mcstructure` 的调色板观测集（1004 名 / 11889 组合），覆盖回归的基准 |
| `coverage_v2.json` | `python -m lit_tools coverage-v2 --json ...` | 最近一次三档命中率报告 |
| `ghost_map_v2.missing.json` | `python -m lit_tools mapgen-v2` | **BP 缺口工单**：缺哪些 ghost、需要哪些状态键、实测触发多少格 |

约定：

- `generated/` 下的内容属于构建产物，已加入 `.gitignore`；需要固定版本时由发布流程打包进 zip。
- 旧仓库（`3.1.1`）的 `ghost_index.json` / `attached_rules.json` 只作映射口径的参考，不直接拷贝：新实现以 BP 的方块定义 + 映射规则重新生成，并由差分用例锁住行为。
- 任何手工维护的表都必须有对应的校验命令写进 `tools/README.md`，否则 CI 无法拦截漂移。
- 映射表相关的三个命令：`mapgen-v2`（生成）、`check-v2`（静态自洽校验，失败即退出码非 0）、`coverage-v2`（三档统计）。改动族谱后三个都要过。
