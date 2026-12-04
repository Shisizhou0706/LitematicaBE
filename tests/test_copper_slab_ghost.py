"""验证 SG 的双层铜半砖标识选中整块虚影，而不是单层模型。"""

import json
import unittest

from lit_tools import mapgen, paths


class CopperSlabGhostTest(unittest.TestCase):
    def test_double_copper_slabs_use_full_block_geometry(self):
        generated, report = mapgen.build()
        self.assertTrue(report.ok, report.missing_ghosts)
        shipped = json.loads((paths.data_dir() / "ghost_map.json").read_bytes())
        names = json.loads((paths.data_dir() / "structgen/blockmap/blockmap.json").read_bytes())["nameMap"]
        overrides = json.loads((paths.data_dir() / "structgen/blockmap/state_families.json").read_bytes())["nameOverrides"]
        copper = sorted(name for name in names if name.endswith("cut_copper_slab"))
        self.assertEqual(len(copper), 8)
        for name in copper:
            with self.subTest(name=name):
                # BlockMap::doubleName 对切制铜半砖把 double 放在 cut 前。
                target = overrides.get(name, {}).get("name", name.replace("cut_copper_slab", "double_cut_copper_slab"))
                variant = generated["blocks"][target]
                self.assertEqual(variant, shipped["blocks"][target])
                single = generated["blocks"][name]["states"]["type"]
                self.assertEqual(variant, single["double"])
                self.assertNotEqual(variant, single["bottom"])
                self.assertNotEqual(variant, single["top"])
                ghost = variant["ghost"]
                path = paths.bp_dir() / "blocks" / (ghost.removeprefix("lit:") + ".json")
                block = json.loads(path.read_bytes())["minecraft:block"]
                self.assertEqual(block["description"]["identifier"], ghost)
                self.assertEqual(block["components"]["minecraft:geometry"], "minecraft:geometry.full_block")
