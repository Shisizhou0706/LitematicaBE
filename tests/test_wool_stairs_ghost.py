"""离线验证羊毛楼梯的映射、BP 状态、RP 模型及贴图闭环。"""

import json
import unittest
from pathlib import Path

from lit_tools import mapgen, paths


COLORS = set("black blue brown cyan gray green light_blue light_gray lime magenta orange pink purple red white yellow".split())
ROTATIONS = {"0": 180, "1": 0, "2": 90, "3": 270}
HALVES = {"0": "", "false": "", "1": "_up", "true": "_up"}


def load_json(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8-sig"))


class WoolStairGhostTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.generated, cls.report = mapgen.build()
        cls.rp = paths.rp_dir()
        cls.atlas = load_json(cls.rp / "textures" / "terrain_texture.json")["texture_data"]

    def test_runtime_map_is_current(self):
        self.assertTrue(self.report.ok, self.report.missing_ghosts)
        self.assertEqual(self.generated, load_json(paths.data_dir() / "ghost_map.json"))

    def test_direction_and_half_mapping(self):
        entries = {k: v for k, v in self.generated["blocks"].items() if k.endswith("_wool_stairs")}
        self.assertEqual(set(entries), {f"minecraft:{color}_wool_stairs" for color in COLORS})
        for color in sorted(COLORS):
            with self.subTest(color=color):
                ghost = f"lit:g_{color}_wool_stairs"
                entry = entries[f"minecraft:{color}_wool_stairs"]
                self.assertEqual(entry["ghost"], ghost)
                self.assertEqual(entry["states"], {"upside_down_bit": {
                    value: {"ghost": ghost + suffix} for value, suffix in HALVES.items()
                }})
                self.assertEqual(entry["set"]["lit:dir"], {
                    "from": "weirdo_direction", "map": {direction: int(direction) for direction in ROTATIONS}
                })
                self.assertEqual(entry["set"]["lit:corner"], {
                    "from": "minecraft:corner", "map": {value: value for value in mapgen.STAIR_CORNERS}
                })

    def test_bp_and_rp_contract(self):
        for suffix in ("", "_up"):
            geo = load_json(self.rp / "models" / "blocks" / f"lit_stairs{suffix}.json")["minecraft:geometry"][0]
            self.assertEqual(geo["description"]["identifier"], f"geometry.lit_stairs{suffix}")
            for color in sorted(COLORS):
                with self.subTest(color=color, half=suffix or "bottom"):
                    block_id = f"g_{color}_wool_stairs{suffix}"
                    self.check_block(block_id, color, geo["description"]["identifier"])

    def test_combined_stair_variants(self):
        for name in ("end_stone_brick_stairs", "prismarine_brick_stairs"):
            entry = self.generated["blocks"][f"minecraft:{name}"]
            self.assertEqual(entry["ghost"], f"lit:g_{name}")
            block = load_json(paths.bp_dir() / "blocks" / f"g_{name}.json")["minecraft:block"]
            permutations = {row["condition"]: row["components"] for row in block["permutations"]}
            direction = entry["set"]["lit:dir"]
            upside = entry["set"]["lit:upside"]
            self.assertEqual((direction["from"], upside["from"]), ("weirdo_direction", "upside_down_bit"))
            for source_half, suffix in HALVES.items():
                for source_dir, yaw in ROTATIONS.items():
                    half, facing = upside["map"][source_half], direction["map"][source_dir]
                    key = f"q.block_state('lit:upside') == {half} && q.block_state('lit:dir') == {facing}"
                    variant = permutations[key]
                    self.assertEqual(variant["minecraft:geometry"], f"geometry.lit_stairs{suffix}")
                    self.assertEqual(variant["minecraft:transformation"]["rotation"], [0, yaw, 0])

    def check_block(self, block_id: str, color: str, geometry: str) -> None:
        bp = load_json(paths.bp_dir() / "blocks" / f"{block_id}.json")["minecraft:block"]
        self.assertEqual(bp["description"]["identifier"], f"lit:{block_id}")
        self.assertEqual(bp["description"]["states"], {
            "lit:dir": {"values": {"min": 0, "max": 3}}, "lit:corner": list(mapgen.STAIR_CORNERS),
        })
        self.assertEqual(bp["components"]["minecraft:geometry"], geometry)
        material = bp["components"]["minecraft:material_instances"]["*"]
        self.assertEqual(material["texture"], f"ghost_{color}_wool")
        self.assertEqual(material["render_method"], "alpha_test")
        texture = self.rp / (self.atlas[material["texture"]]["textures"] + ".png")
        self.assertTrue(texture.is_file(), texture)
        self.assertEqual(len(bp["permutations"]), 8)
        self.assertEqual({
            p["condition"]: p["components"]["minecraft:transformation"]["rotation"]
            for p in bp["permutations"] if "minecraft:transformation" in p["components"]
        }, {f"q.block_state('lit:dir') == {direction}": [0, yaw, 0] for direction, yaw in ROTATIONS.items()})
        self.assertEqual(bp["components"]["minecraft:transformation"]["rotation"], [0, ROTATIONS["0"], 0])


if __name__ == "__main__":
    unittest.main()
