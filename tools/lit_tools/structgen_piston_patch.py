"""给 StructGen 的映射数据打「活塞补丁」，供 piston-test 插件使用。

为什么要单独打补丁：
  StructGen 1.0.1 的 blockmap/state_families 里**没有活塞**（piston / sticky_piston /
  piston_head 都没有族规则，global 里也没有 facing），所以 mapStateString 会把
  facing / extended / short / type 全部丢进 droppedKeys；同时 nameMap 把
  piston_head 映射成 `minecraft:piston_head`（BDS 里不存在，真实名字是
  `piston_arm_collision` / `sticky_piston_arm_collision`）。

本脚本只改 `resources/data/structgen/blockmap/` 这份**副本**，不动 StructGen 原包。

用法：
    cd piston-test/LitematicaBE-26.60
    python tools/lit_tools/structgen_piston_patch.py
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve()
PROJECT = HERE.parents[2]
DATA = PROJECT / "resources" / "data" / "structgen" / "blockmap"

# 活塞族：Java facing → Bedrock facing_direction；其余活塞独有键丢弃。
#
# 注意 match 的语义（实测）：StructGen 的族匹配只接受「精确名」或「前缀 * 的后缀匹配」
# （`*piston` 命中 piston/sticky_piston，`piston*` 命中 piston/piston_head，
#  `*piston*` 中间星**不生效**）。所以这里必须写精确名单。
PISTON_FAMILY = {
    "match": ["piston", "sticky_piston", "piston_head"],
    "schema": {
        "facing_direction": {
            "type": "int",
            "domain": ["0", "1", "2", "3", "4", "5"],
        }
    },
    "java": {
        "facing": {
            "to": "facing_direction",
            "type": "int",
            "map": {"down": 0, "up": 1, "north": 2, "south": 3, "west": 4, "east": 5},
        },
        "extended": {"drop": True},
        "short": {"drop": True},
        "type": {"drop": True},
        "waterlogged": {"drop": True},
    },
    "evidence": (
        "piston-test 补丁：facing 的 0..5 序与本项目 convertJavaState 一致；"
        "Bedrock 无 extended/short（伸出自臂方块表达）；"
        "名字见 bedrock_server_mod.exe：piston / sticky_piston / piston_arm_collision / "
        "sticky_piston_arm_collision，无 piston_head。待 /litab probe 实机复核。"
    ),
}


def main() -> int:
    blockmap_path = DATA / "blockmap.json"
    families_path = DATA / "state_families.json"
    for path in (blockmap_path, families_path):
        if not path.is_file():
            print(f"missing: {path}", file=sys.stderr)
            return 1

    blockmap = json.loads(blockmap_path.read_text(encoding="utf-8"))
    families = json.loads(families_path.read_text(encoding="utf-8"))

    changes: list[str] = []

    # 1) 名字：piston_head → piston_arm_collision（BDS 只有臂方块）。
    old = blockmap["nameMap"].get("minecraft:piston_head")
    blockmap["nameMap"]["minecraft:piston_head"] = ["minecraft:piston_arm_collision", "exe"]
    if old != ["minecraft:piston_arm_collision", "exe"]:
        changes.append(f"nameMap piston_head: {old} -> ['minecraft:piston_arm_collision', 'exe']")

    # 2) 族：piston 的 facing 映射。
    old_family = families["families"].get("piston")
    families["families"]["piston"] = PISTON_FAMILY
    if old_family != PISTON_FAMILY:
        changes.append("families.piston: " + ("updated" if old_family else "added"))

    blockmap_path.write_text(json.dumps(blockmap, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    families_path.write_text(json.dumps(families, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")

    print(f"patched: {blockmap_path.relative_to(PROJECT)}")
    print(f"patched: {families_path.relative_to(PROJECT)}")
    for change in changes:
        print("  -", change)
    if not changes:
        print("  (already patched)")
    print(f"families now: {len(families['families'])}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
