"""离线验证所有楼梯 BP/RP 状态、形状和缓存 Java 资产的对应关系。"""

import itertools
import json
import os
import re
import unittest
from collections import Counter
from pathlib import Path
from zipfile import ZipFile

from lit_tools import paths, stair_corners


ROTATIONS = (180, 0, 90, 270)
BLOCKS = paths.bp_dir() / "blocks"
MODELS = paths.rp_dir() / "models" / "blocks"
STATE_FAMILIES = paths.data_dir() / "java_blockmap" / "state_families.json"
GEOMETRY = "minecraft:geometry"
TRANSFORM = "minecraft:transformation"
COMBINED = {"g_end_stone_brick_stairs", "g_prismarine_brick_stairs"}
CONDITION = re.compile(r"q\.block_state\('([^']+)'\) == (?:'([^']+)'|([0-3]))")


def load_json(path: Path) -> dict:
    return json.loads(path.read_bytes())


def sg_stairs() -> dict:
    return load_json(STATE_FAMILIES)["families"]["stairs"]


def octants(cubes) -> set[tuple[int, int, int]]:
    occupied = set()
    for lo, hi in cubes:
        for lower, upper in zip(lo, hi):
            if not (0 <= lower < upper <= 2):
                raise ValueError(f"台阶不是半格对齐：{lo}, {hi}")
        for cell in itertools.product(*(range(lower, upper) for lower, upper in zip(lo, hi))):
            if cell in occupied:
                raise ValueError(f"重复的台阶八分体：{cell}")
            occupied.add(cell)
    return occupied


def grid_coord(value: float) -> int:
    result, rem = divmod(value, 8)
    if rem:
        raise ValueError(f"台阶坐标不是半格对齐：{value}")
    return int(result)


def rp_octants(identifier: str) -> set[tuple[int, int, int]]:
    geo = load_json(MODELS / (identifier.removeprefix("geometry.") + ".json"))[GEOMETRY][0]
    if geo["description"]["identifier"] != identifier:
        raise ValueError(f"无效的 RP 模型标识符：{identifier}")
    bounds = []
    for cube in geo["bones"][0]["cubes"]:
        x, y, z = cube["origin"]
        dx, dy, dz = cube["size"]
        # 转换到世界坐标网格：模型的 +X 指向西，+Z 指向南。
        bounds.append((tuple(map(grid_coord, (8 - x - dx, y, z + 8))),
                       tuple(map(grid_coord, (8 - x, y + dy, z + dz + 8)))))
    return octants(bounds)


def rotate_y(cells, angle):
    for _ in range((angle % 360) // 90):
        cells = {(1 - z, y, x) for x, y, z in cells}
    return cells


def selected_components(block, states):
    result = dict(block["components"])
    for row in block["permutations"]:
        predicates = [CONDITION.fullmatch(s) for s in row["condition"].split(" && ")]
        if not all(predicates):
            raise ValueError(f"无法离线验证的条件：{row['condition']}")
        if all(states[key] == (string if string is not None else int(number))
               for key, string, number in [p.groups() for p in predicates]):
            result.update(row["components"])
    return result


class StairCornerTest(unittest.TestCase):
    def test_every_bp_state(self):
        shapes = sg_stairs()["schema"]["minecraft:corner"]["domain"]
        counts = Counter()
        for path in sorted(BLOCKS.glob("g_*_stairs*.json")):
            block = load_json(path)["minecraft:block"]
            states = block["description"]["states"]
            if "lit:dir" not in states:
                continue
            with self.subTest(block=path.stem):
                combined = path.stem in COMBINED
                counts["combined" if combined else "up" if path.stem.endswith("_up") else "down"] += 1
                self.assertEqual(states["lit:corner"], shapes)
                self.assertEqual("lit:upside" in states, combined)
                self.assertEqual(len(block["permutations"]), 16 if combined else 8)
                for row in block["permutations"][-(8 if combined else 4):]:
                    self.assertEqual(set(row["components"]), {GEOMETRY})
                halves = (0, 1) if combined else (int(path.stem.endswith("_up")),)
                for half, (direction, yaw), shape in itertools.product(halves, enumerate(ROTATIONS), shapes):
                    result = selected_components(block, {"lit:dir": direction, "lit:upside": half, "lit:corner": shape})
                    base = ("geometry.lit_fixed_sandstone_stairs" if "_sandstone_stairs" in path.stem
                            else "geometry.lit_stairs")
                    geometry = base + ("" if shape == "none" else "_" + shape) + ("_up" if half else "")
                    self.assertEqual(result[GEOMETRY], geometry)
                    self.assertEqual(result[TRANSFORM]["rotation"], [0, yaw, 0])
                    self.assertEqual(result["minecraft:material_instances"], block["components"]["minecraft:material_instances"])
        self.assertEqual(counts, {"down": 98, "up": 98, "combined": 2})

    def test_exact_default_model_octants_and_mirrored_halves(self):
        # 西向模型相对于世界：左为南，右为北。此预期亦由 Java 缓存复核。
        steps = {
            "none": {(0, 0), (0, 1)},
            "inner_left": {(0, 0), (0, 1), (1, 1)},
            "inner_right": {(0, 0), (0, 1), (1, 0)},
            "outer_left": {(0, 1)},
            "outer_right": {(0, 0)},
        }
        for upside, (shape, step) in itertools.product((False, True), steps.items()):
            with self.subTest(upside=upside, shape=shape):
                base = {(x, int(upside), z) for x, z in itertools.product(range(2), repeat=2)}
                expected = base | {(x, int(not upside), z) for x, z in step}
                self.assertEqual(rp_octants(stair_corners.model_id(shape, upside)), expected)

    @unittest.skipUnless(os.environ.get("STRUCTGEN_JAVA_JAR"), "未指定本地 Java 缓存 STRUCTGEN_JAVA_JAR")
    def test_all_sg_states_match_actual_java_shapes(self):
        with ZipFile(os.environ["STRUCTGEN_JAVA_JAR"]) as jar:
            self.check_java_shapes(jar)

    def check_java_shapes(self, jar):
        root = "assets/minecraft/"
        variants = json.loads(jar.read(root + "blockstates/oak_stairs.json"))["variants"]
        sg = sg_stairs()["java"]
        self.assertEqual(len(variants), 40)
        block = load_json(BLOCKS / "g_end_stone_brick_stairs.json")["minecraft:block"]
        for key, variant in variants.items():
            with self.subTest(java_state=key):
                java = dict(item.split("=") for item in key.split(","))
                states = {target: sg[source]["map"][java[source]] for target, source in (
                    ("lit:dir", "facing"), ("lit:upside", "half"), ("lit:corner", "shape"))}
                model = variant["model"].removeprefix("minecraft:")
                doc = json.loads(jar.read(f"{root}models/{model}.json"))
                while "elements" not in doc:
                    parent = doc["parent"].removeprefix("minecraft:")
                    doc = json.loads(jar.read(f"{root}models/{parent}.json"))
                expected = octants((tuple(map(grid_coord, e["from"])), tuple(map(grid_coord, e["to"])))
                                   for e in doc["elements"])
                if variant.get("x", 0) == 180:
                    expected = {(x, 1 - y, 1 - z) for x, y, z in expected}
                expected = rotate_y(expected, variant.get("y", 0))
                components = selected_components(block, states)
                # Java 的 blockstate Y 旋转与基岩 BP 的 Y 旋转在此世界坐标网格中符号相反。
                yaw = components[TRANSFORM]["rotation"][1]
                self.assertEqual(rotate_y(rp_octants(components[GEOMETRY]), -yaw), expected)

    def test_generated_resources_are_current(self):
        generated = stair_corners.outputs()
        self.assertEqual(len(generated), 216)
        self.assertEqual([str(path) for path, data in generated.items() if path.read_bytes() != data], [])


if __name__ == "__main__":
    unittest.main()
