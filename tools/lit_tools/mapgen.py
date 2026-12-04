"""把旧的 ``ghost_index.json`` 转成运行期映射表 ``ghost_map.json``，并做一致性校验。

为什么要转：

* 旧表是 3.x（LSE JS）时代的产物，``javaMap`` 与 ``javaMapByState`` 两套入口、``_default`` 回退；
* 新实现要能「一个方块一个条目」地维护，同时允许两件旧表没有的能力：
  - ``{state}`` 模板：``"ghost": "lit:g_piston_side_f{facing_direction}"``，少写一堆重复条目；
  - ``set``：给 ghost 追加/覆盖状态键（例如将来某个 ghost 用 ``lit:dir`` 表达朝向）。
* 转换是一次性的，运行期只读 ``ghost_map.json``；因此这里不做任何「运行时猜测」，
  所有不合法的 ghost 名都必须在生成阶段被拦下。

输出结构（schema 1）::

    {
      "schema": 1,
      "default": "lit:g_generic",
      "blocks": {
        "minecraft:stone": {"ghost": "lit:g_stone"},
        "minecraft:piston": {
          "states": {
            "extended_bit": {
              "0": {"states": {"facing_direction": {"0": {"ghost": "..."}, "_default": {"ghost": "..."}}}},
              "1": {"ghost": "..."}
            }
          },
          "default": "lit:g_piston_side_f1"
        }
      }
    }
"""

from __future__ import annotations

import json
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path

from . import paths
from .stair_corners import DIR_YAWS, SANDSTONE_STRAIGHT, STRAIGHT

SCHEMA_VERSION = 1
DEFAULT_GHOST = "lit:g_generic"
WOOL_COLORS = (
    "black", "blue", "brown", "cyan", "gray", "green", "light_blue", "light_gray",
    "lime", "magenta", "orange", "pink", "purple", "red", "white", "yellow",
)


@dataclass
class Report:
    blocks: int = 0
    with_states: int = 0
    leaves: int = 0
    max_depth: int = 0
    missing_ghosts: list[tuple[str, str]] = field(default_factory=list)
    depth_histogram: Counter = field(default_factory=Counter)

    @property
    def ok(self) -> bool:
        return not self.missing_ghosts


def _ghost_ids() -> set[str]:
    """从 BP 读出全部 ghost 方块 identifier（运行期只能引用这些名字）。"""
    ids: set[str] = set()
    for json_path in sorted((paths.bp_dir() / "blocks").glob("*.json")):
        doc = json.loads(json_path.read_text(encoding="utf-8-sig"))
        identifier = (doc.get("minecraft:block") or {}).get("description", {}).get("identifier")
        if identifier:
            ids.add(identifier)
    return ids


def _normalise_tree(node, report: Report, depth: int = 0):
    """把「状态值 → ghost 名 / 子树」的树规范化成 schema 1 的形状。"""
    report.max_depth = max(report.max_depth, depth)
    if isinstance(node, str):
        report.leaves += 1
        return {"ghost": node}
    if not isinstance(node, dict):
        return None

    out: dict = {}
    for key, value in node.items():
        # `_default`（旧表）与 `default`（新表）都是同层兜底，统一成 `_default`。
        if key in ("_default", "default"):
            normalised = _normalise_tree(value, report, depth + 1)
            if normalised is not None:
                out["_default"] = normalised
            continue
        normalised = _normalise_tree(value, report, depth + 1)
        if normalised is not None:
            out[str(key)] = normalised
    return out


def _wire_wool_stairs(index: dict, blocks: dict) -> None:
    """把羊毛楼梯的 BP 方向状态接到 Bedrock 楼梯状态；复用已有的上下半部规则。"""
    expected_direction = {"type": "int", "min": 0, "max": 3, "default": 0, "from": "weirdo_direction"}
    for color in WOOL_COLORS:
        name = f"minecraft:{color}_wool_stairs"
        bottom = f"lit:g_{color}_wool_stairs"
        for ghost, geometry in ((bottom, "stairs"), (f"{bottom}_up", "stairs_up")):
            model = index["blocks"].get(ghost, {})
            if model.get("geometry") != geometry or model.get("states", {}).get("lit:dir") != expected_direction:
                raise ValueError(f"{ghost} 的楼梯几何或方向 schema 不符")

        entry = blocks.get(name, {})
        halves = entry.get("states", {}).get("upside_down_bit", {})
        if (entry.get("ghost"), halves.get("0"), halves.get("1")) != (
            bottom, {"ghost": bottom}, {"ghost": f"{bottom}_up"},
        ):
            raise ValueError(f"{name} 缺少已有的羊毛楼梯半部映射")
        # 存档／映射可能把 TAG_Byte 的布尔值转成数字或布尔文本。
        halves.update({"false": halves["0"], "true": halves["1"]})
        entry["set"] = {"lit:dir": {"from": "weirdo_direction", "map": {str(i): i for i in range(4)}}}


STAIR_CORNERS = ("none", "inner_left", "inner_right", "outer_left", "outer_right")
STAIR_CORNER_BINDING = {"from": "minecraft:corner", "map": {value: value for value in STAIR_CORNERS}}


def _wire_registered_stairs(blocks: dict) -> None:
    """只给明确声明四向的直楼梯模型传入 SG 的方向编号。"""
    bp = paths.bp_dir() / "blocks"
    models = {}
    corner_models = set()
    for path in bp.glob("g_*stairs*.json"):
        definition = json.loads(path.read_text(encoding="utf-8-sig"))["minecraft:block"]
        identifier = definition["description"]["identifier"]
        state = definition["description"].get("states", {}).get("lit:dir")
        if state != {"values": {"min": 0, "max": 3}}:
            continue
        rotations = {item["condition"]: item["components"].get("minecraft:transformation", {}).get("rotation")
                     for item in definition.get("permutations", [])
                     if "minecraft:transformation" in item["components"]}
        expected = {f"q.block_state('lit:dir') == {i}": [0, yaw, 0]
                    for i, yaw in enumerate(DIR_YAWS)}
        if rotations == expected:
            models[identifier] = definition["components"].get("minecraft:geometry")
            if definition["description"].get("states", {}).get("lit:corner") == list(STAIR_CORNERS):
                corner_models.add(identifier)
    for name, entry in blocks.items():
        if not name.endswith("_stairs"):
            continue
        halves = entry.get("states", {}).get("upside_down_bit", {})
        bottom, top = halves.get("0", {}), halves.get("1", {})
        base = models.get(bottom.get("ghost"))
        if base not in (STRAIGHT, SANDSTONE_STRAIGHT) or models.get(top.get("ghost")) != f"{base}_up":
            continue
        halves.update({"false": bottom, "true": top})
        entry.setdefault("set", {})["lit:dir"] = {
            "from": "weirdo_direction", "map": {str(i): i for i in range(4)},
        }
        if {bottom["ghost"], top["ghost"]} <= corner_models:
            entry["set"]["lit:corner"] = STAIR_CORNER_BINDING


def _wire_combined_stairs(blocks: dict) -> None:
    """复用同一 ID 内声明的方向和上下半状态。"""
    for name in ("end_stone_brick_stairs", "prismarine_brick_stairs"):
        entry = blocks[f"minecraft:{name}"]
        path = paths.bp_dir() / "blocks" / f"g_{name}.json"
        block = json.loads(path.read_text(encoding="utf-8-sig"))["minecraft:block"]
        if entry["ghost"] != block["description"]["identifier"]:
            raise ValueError(f"{name} 的楼梯虚影标识不符")
        expected = {
            f"q.block_state('lit:upside') == {half} && q.block_state('lit:dir') == {direction}":
                (f"geometry.lit_stairs{'_up' if half else ''}", [0, yaw, 0])
            for half in (0, 1) for direction, yaw in enumerate(DIR_YAWS)
        }
        actual = {row["condition"]: (row["components"]["minecraft:geometry"],
                  row["components"]["minecraft:transformation"]["rotation"])
                  for row in block["permutations"] if "minecraft:transformation" in row["components"]}
        states = block["description"]["states"]
        if actual != expected or states.get("lit:dir") != {"values": {"min": 0, "max": 3}} or (
            states.get("lit:upside") != {"values": {"min": 0, "max": 1}}
        ):
            raise ValueError(f"{name} 的楼梯虚影状态或旋转不符")
        entry["set"] = {
            "lit:dir": {"from": "weirdo_direction", "map": {str(i): i for i in range(4)}},
            "lit:upside": {"from": "upside_down_bit", "map": {"0": 0, "false": 0, "1": 1, "true": 1}},
        }
        if states.get("lit:corner") == list(STAIR_CORNERS):
            entry["set"]["lit:corner"] = STAIR_CORNER_BINDING


def _wire_registered_doors(blocks: dict) -> None:
    """门的四向和开门铰链只写入行为包实际声明的模型。"""
    bp = paths.bp_dir() / "blocks"
    direction = {"from": "cardinal_direction", "map": {"south": 0, "west": 1, "north": 2, "east": 3}}
    for name, entry in blocks.items():
        if not name.endswith("_door"):
            continue
        opened = entry.get("states", {}).get("open_bit", {})
        variants = []
        for bit in ("0", "1"):
            halves = opened.get(bit, {}).get("upper_block_bit", {})
            for half in ("0", "1"):
                leaf = halves.get(half, {})
                ghost = leaf.get("ghost", "")
                if not ghost.startswith("lit:g_"):
                    break
                p = bp / (ghost.removeprefix("lit:") + ".json")
                if not p.is_file():
                    break
                definition = json.loads(p.read_text(encoding="utf-8-sig"))["minecraft:block"]
                schema = definition["description"].get("states", {})
                if schema.get("lit:dir") != {"values": {"min": 0, "max": 3}}:
                    break
                hinge = "lit:hinge" in schema
                if hinge != (bit == "1") or len(definition.get("permutations", [])) != (8 if hinge else 4):
                    break
                variants.append((leaf, hinge))
        if len(variants) != 4:
            continue
        entry.setdefault("set", {})["lit:dir"] = direction
        for leaf, hinge in variants:
            if hinge:
                leaf.setdefault("set", {})["lit:hinge"] = {"from": "door_hinge_bit", "map": {
                    "0": False, "1": True, "false": False, "true": True,
                }}
        for bit, text in (("0", "false"), ("1", "true")):
            opened[bit]["upper_block_bit"]["false"] = opened[bit]["upper_block_bit"]["0"]
            opened[bit]["upper_block_bit"]["true"] = opened[bit]["upper_block_bit"]["1"]
            opened[text] = opened[bit]


def build() -> tuple[dict, Report]:
    source = paths.data_dir() / "source" / "ghost_index.json"
    if not source.is_file():
        raise FileNotFoundError(f"缺少转换输入：{source}")

    index = json.loads(source.read_text(encoding="utf-8"))
    report = Report()

    blocks: dict[str, dict] = {}

    # 1. 方块级映射（无状态）→ {"ghost": ...}
    for java_name, ghost in (index.get("javaMap") or {}).items():
        blocks[java_name] = {"ghost": ghost}

    # 2. 状态树映射 → {"states": {...}, "default": javaMap[java] 或树内 _default}
    for java_name, tree in (index.get("javaMapByState") or {}).items():
        entry = blocks.setdefault(java_name, {})
        normalised = _normalise_tree(tree, report)
        if normalised:
            entry["states"] = normalised
            report.with_states += 1
            report.depth_histogram[report.max_depth] += 1
        if "ghost" not in entry:
            fallback = (index.get("javaMap") or {}).get(java_name)
            if fallback:
                entry["default"] = fallback

    _wire_wool_stairs(index, blocks)
    _wire_registered_stairs(blocks)
    _wire_combined_stairs(blocks)
    _wire_registered_doors(blocks)
    direction = {"from": "cardinal_direction", "map": {"south": 0, "west": 1, "north": 2, "east": 3}}
    bit = {"0": 0, "1": 1, "false": 0, "true": 1}
    for prefix in ("unpowered", "powered"):
        blocks[f"minecraft:{prefix}_repeater"]["set"] = {
            "lit:dir": direction,
            "lit:delay": {"from": "repeater_delay", "map": {str(i): i for i in range(4)}},
            "lit:powered": "1" if prefix == "powered" else "0",
        }
        blocks[f"minecraft:{prefix}_comparator"]["set"] = {
            "lit:dir": direction,
            "lit:mode": {"from": "output_subtract_bit", "map": bit},
            "lit:powered": {"from": "output_lit_bit", "map": bit},
        }
    faces = ("down", "up", "north", "south", "west", "east")
    blocks["minecraft:observer"]["set"] = {
        "lit:facing": {"from": "facing_direction", "map": {face: i for i, face in enumerate(faces)}},
    }
    for name in ("dropper", "dispenser"):
        blocks[f"minecraft:{name}"]["set"] = {
            "lit:facing": {"from": "facing_direction", "map": {str(i): i for i in range(6)}},
        }
    lever_faces = ("north", "south", "east", "west", "up_north_south", "up_east_west",
                   "down_north_south", "down_east_west")
    open_bit = {"from": "open_bit", "map": {"0": False, "1": True, "false": False, "true": True}}
    blocks["minecraft:lever"]["set"] = {
        "lit:lever_face": {"from": "lever_direction", "map": {face: face for face in lever_faces}},
        "lit:open": open_bit,
    }
    blocks["minecraft:redstone_torch"]["set"] = {
        "lit:dir": {"from": "torch_facing_direction", "map": {"east": 0, "west": 1, "south": 2, "north": 3, "top": 4}},
    }
    blocks["minecraft:fence_gate"] = {"ghost": "lit:g_oak_fence_gate"}
    for entry in blocks.values():
        if entry.get("ghost", "").endswith("_fence_gate"):
            entry["set"] = {"lit:dir": direction, "lit:open": open_bit}
    blocks["minecraft:golden_rail"] = {"ghost": "lit:g_powered_rail"}
    blocks["minecraft:trip_wire"] = {"ghost": "lit:g_tripwire"}
    report.blocks = len(blocks)

    # 3. 校验：所有 ghost 名必须是 BP 里真实存在的 identifier
    ghosts = _ghost_ids()

    def walk(node, java_name: str) -> None:
        if not isinstance(node, dict):
            return
        ghost = node.get("ghost")
        if isinstance(ghost, str):
            # 模板占位（{state}）无法静态展开，只校验静态名字
            if "{" not in ghost and ghost not in ghosts:
                report.missing_ghosts.append((java_name, ghost))
        for value in node.values():
            walk(value, java_name)

    for java_name, entry in blocks.items():
        walk(entry, java_name)
        default = entry.get("default")
        if isinstance(default, str) and "{" not in default and default not in ghosts:
            report.missing_ghosts.append((java_name, default))

    payload = {
        "schema": SCHEMA_VERSION,
        "source": "resources/data/source/ghost_index.json",
        "default": index.get("genericId") or DEFAULT_GHOST,
        "blocks": blocks,
    }
    return payload, report


def write(target: Path | None = None) -> tuple[Path, Report]:
    payload, report = build()
    if not report.ok:
        sample = report.missing_ghosts[:10]
        raise ValueError(f"{len(report.missing_ghosts)} 个 ghost 名不在 BP 里，例：{sample}")

    target = target or (paths.data_dir() / "ghost_map.json")
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(json.dumps(payload, ensure_ascii=False, separators=(",", ":")) + "\n", encoding="utf-8")
    return target, report
