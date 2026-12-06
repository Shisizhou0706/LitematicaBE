"""离线验证羊毛楼梯的映射、BP 状态、RP 模型及贴图闭环。"""

import json
import unittest
from pathlib import Path

from lit_tools import paths
from lit_tools.ghostmap_v2 import GhostMapV2, load_registry, load_table
from lit_tools.stair_corners import CORNERS


COLORS = set("black blue brown cyan gray green light_blue light_gray lime magenta orange pink purple red white yellow".split())
ROTATIONS = {"0": 180, "1": 0, "2": 90, "3": 270}
HALVES = {"0": "", "false": "", "1": "_up", "true": "_up"}


def load_json(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8-sig"))


class WoolStairGhostTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.engine = GhostMapV2(
            load_table(paths.data_dir() / "ghost_map_v2.json"), load_registry(paths.bp_dir())
        )
        cls.rp = paths.rp_dir()
        cls.atlas = load_json(cls.rp / "textures" / "terrain_texture.json")["texture_data"]

    def test_direction_and_half_mapping(self):
        for color in sorted(COLORS):
            name = f"{color}_wool_stairs"
            for half, suffix in HALVES.items():
                for direction in ROTATIONS:
                    for corner in CORNERS:
                        with self.subTest(color=color, half=half, direction=direction, corner=corner):
                            self.check_mapping(name, name + suffix, half, direction, corner)

    def test_bp_and_rp_contract(self):
        for suffix in ("", "_up"):
            geo = load_json(self.rp / "models" / "blocks" / f"lit_stairs{suffix}.json")["minecraft:geometry"][0]
            self.assertEqual(geo["description"]["identifier"], f"geometry.lit_stairs{suffix}")
            for color in sorted(COLORS):
                with self.subTest(color=color, half=suffix or "bottom"):
                    block_id = f"g_{color}_wool_stairs{suffix}"
                    self.check_block(block_id, color, geo["description"]["identifier"])

    def test_stair_aliases_keep_both_halves(self):
        for source, target in (("end_stone_brick_stairs", "end_brick_stairs"),
                               ("prismarine_brick_stairs", "prismarine_bricks_stairs")):
            for half, suffix in HALVES.items():
                with self.subTest(source=source, half=half):
                    self.check_mapping(source, target + suffix, half, "2", "outer_right")

    def check_mapping(self, name: str, target: str, half: str, direction: str, corner: str) -> None:
        match = self.engine.resolve(f"minecraft:{name}", {
            "upside_down_bit": half, "weirdo_direction": direction, "minecraft:corner": corner,
        })
        self.assertEqual(match.ghost, f"lit:g_{target}")
        self.assertEqual(match.states, {"lit:dir": direction, "lit:corner": corner})

    def check_block(self, block_id: str, color: str, geometry: str) -> None:
        bp = load_json(paths.bp_dir() / "blocks" / f"{block_id}.json")["minecraft:block"]
        self.assertEqual(bp["description"]["identifier"], f"lit:{block_id}")
        self.assertEqual(bp["description"]["states"], {
            "lit:dir": {"values": {"min": 0, "max": 3}}, "lit:corner": list(CORNERS),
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
