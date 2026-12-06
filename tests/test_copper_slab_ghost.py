"""验证 SG 的双层铜半砖标识选中整块虚影，而不是单层模型。"""

import json
import unittest

from lit_tools import paths
from lit_tools.ghostmap_v2 import GhostMapV2, load_registry, load_table


class CopperSlabGhostTest(unittest.TestCase):
    def test_double_copper_slabs_use_full_block_geometry(self):
        engine = GhostMapV2(
            load_table(paths.data_dir() / "ghost_map_v2.json"), load_registry(paths.bp_dir())
        )
        data = paths.data_dir() / "java_blockmap"
        names = json.loads((data / "blockmap.json").read_bytes())["nameMap"]
        overrides = json.loads((data / "state_families.json").read_bytes())["nameOverrides"]
        copper = sorted(name for name in names if name.endswith("cut_copper_slab"))
        self.assertEqual(len(copper), 8)
        for name in copper:
            with self.subTest(name=name):
                # JavaBlockMap 对切制铜半砖把 double 放在 cut 前。
                target = overrides.get(name, {}).get("name", name.replace("cut_copper_slab", "double_cut_copper_slab"))
                ghost = engine.resolve(target).ghost
                self.assertEqual(ghost, target.replace("minecraft:", "lit:g_", 1))
                for half, suffix in (("bottom", ""), ("top", "_top")):
                    single = engine.resolve(name, {"minecraft:vertical_half": half})
                    self.assertEqual(single.ghost, name.replace("minecraft:", "lit:g_", 1) + suffix)
                    self.assertNotEqual(single.ghost, ghost)
                path = paths.bp_dir() / "blocks" / (ghost.removeprefix("lit:") + ".json")
                block = json.loads(path.read_bytes())["minecraft:block"]
                self.assertEqual(block["description"]["identifier"], ghost)
                self.assertEqual(block["components"]["minecraft:geometry"], "minecraft:geometry.full_block")
