"""Check the resource permutations for the directions observed to be reversed in place."""

import json
import re
import unittest
from itertools import product

from lit_tools import paths
from lit_tools.ghostmap_v2 import GhostMapV2, load_registry, load_table


BP = paths.bp_dir() / "blocks"
GEOMETRY = "minecraft:geometry"
TRANSFORM = "minecraft:transformation"
PREDICATE = re.compile(r"q\.block_state\('([^']+)'\) (==|>=) ('[^']+'|\d+|true|false)")


def block(ghost):
    return json.loads((BP / f"{ghost.rsplit(':', 1)[-1]}.json").read_bytes())["minecraft:block"]


def selected_components(definition, states):
    def matches(key, comparison, value):
        actual = states.get(key)
        if comparison == ">=":
            return actual is not None and int(actual) >= int(value)
        return actual == value.strip("'")

    components = dict(definition["components"])
    for row in definition.get("permutations", []):
        predicates = [PREDICATE.fullmatch(part) for part in row["condition"].split(" && ")]
        if not all(predicates):
            raise ValueError(row["condition"])
        if all(matches(*match.groups()) for match in predicates):
            components.update(row["components"])
    return components


class DirectionalGhostTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.engine = GhostMapV2(
            load_table(paths.data_dir() / "ghost_map_v2.json"), load_registry(paths.bp_dir())
        )

    def from_source(self, name, states):
        hit = self.engine.resolve("minecraft:" + name, states)
        self.assertNotEqual(hit.kind, "Generic", name)
        return selected_components(block(hit.ghost), hit.states)

    def test_signs_and_banners_use_compatible_rotation_models(self):
        models = paths.rp_dir() / "models/blocks"
        for ghost in ("standing_sign", "acacia_standing_sign", "acacia_hanging_sign", "standing_banner"):
            data = json.loads((BP / f"g_{ghost}.json").read_bytes())
            self.assertLessEqual(tuple(map(int, data["format_version"].split("."))), (1, 21, 132))
            definition = data["minecraft:block"]
            base = definition["components"][GEOMETRY]["identifier"]
            rotated = json.loads((models / f"{base.removeprefix('geometry.')}_rotations.json").read_bytes())
            by_id = {item["description"]["identifier"]: item["bones"][0] for item in rotated[GEOMETRY]}
            for direction in range(16):
                with self.subTest(ghost=ghost, direction=direction):
                    components = selected_components(definition, {"lit:dir": str(direction), "lit:hanging": "true"})
                    geometry = components[GEOMETRY]
                    self.assertNotIn("n_way_visual_rotation", geometry)
                    if direction:
                        model = by_id[geometry["identifier"]]
                        self.assertEqual(model["rotation"][1] % 360, (-22.5 * direction) % 360)
                    else:
                        self.assertEqual(geometry["identifier"], base)
            if "hanging_sign" in ghost:
                wall = selected_components(definition, {"lit:dir": "7", "lit:hanging": "false", "lit:facing": "3"})
                self.assertEqual(wall[GEOMETRY]["identifier"], base)
                self.assertEqual(wall[TRANSFORM]["rotation"], [0, 180, 0])

    def test_prismarine_brick_stair_names_share_both_models(self):
        for name, upside in product(("prismarine_brick_stairs", "prismarine_bricks_stairs"), (0, 1)):
            expected = "lit:g_prismarine_bricks_stairs" + ("_up" if upside else "")
            hit = self.engine.resolve("minecraft:" + name, {
                "upside_down_bit": str(upside),
                "weirdo_direction": "2",
                "minecraft:corner": "outer_right",
            })
            self.assertEqual(hit.ghost, expected)
            self.assertEqual(hit.states, {"lit:dir": "2", "lit:corner": "outer_right"})

    def test_daylight_detector_uses_distinct_inverted_texture(self):
        for suffix in ("", "_inverted"):
            name = "daylight_detector" + suffix
            hit = self.engine.resolve("minecraft:" + name, {"redstone_signal": "9"})
            self.assertEqual(hit.ghost, "lit:g_" + name)
            self.assertEqual(block(hit.ghost)["components"]["minecraft:material_instances"]["up"]["texture"],
                             "ghost_" + name + "_top")

    def test_redstone_wire_retains_flat_and_up_connections(self):
        directions = ("north", "east", "south", "west")
        domain = ("none", "side", "up")
        definition = block("lit:g_redstone_dust_dot")
        visibility = definition["components"][GEOMETRY]["bone_visibility"]
        model = paths.rp_dir() / "models/blocks/lit_redstone_dust.json"
        bones = {bone["name"]: bone["cubes"][0]
                 for bone in json.loads(model.read_bytes())[GEOMETRY][0]["bones"]}
        self.assertEqual(set(bones), set(visibility))

        # In the resource-pack model X increases westward, while Z increases southward.
        for face, (axis, sign) in zip(directions, ((2, -1), (0, -1), (2, 1), (0, 1))):
            flat, up = bones[face], bones[face + "_up"]
            edge = flat["origin"][axis] + (flat["size"][axis] if sign > 0 else 0)
            self.assertEqual(edge, sign * 8)
            self.assertAlmostEqual(up["origin"][axis], edge, delta=0.02)
            self.assertEqual(up["size"][axis], 0)
            self.assertEqual(up["origin"][1], flat["origin"][1])
            self.assertEqual(up["size"][1], 16)

        for values in product(domain, repeat=4):
            source = {f"redstone_{face}": value for face, value in zip(directions, values)}
            hit = self.engine.resolve("minecraft:redstone_wire", {**source, "redstone_signal": "15"})
            with self.subTest(connections=values):
                self.assertEqual(hit.ghost, "lit:g_redstone_dust_dot")
                self.assertEqual(hit.states, {f"lit:{face}": value for face, value in zip(directions, values)})

                def matches(predicate):
                    key, operator, value = re.fullmatch(
                        r"q\.block_state\('([^']+)'\) (==|!=) '([^']+)'", predicate
                    ).groups()
                    return (hit.states[key] == value) == (operator == "==")

                visible = {bone for bone, condition in visibility.items()
                           if any(all(map(matches, group.split(" && "))) for group in condition.split(" || "))}
                expected = {face for face, value in zip(directions, values) if value != "none"}
                expected.update(face + "_up" for face, value in zip(directions, values) if value == "up")
                self.assertEqual(visible, expected | ({"center"} if expected else {"dot"}))

    def test_smooth_quartz_maps_to_six_smooth_faces(self):
        hit = self.engine.resolve("minecraft:smooth_quartz", {"pillar_axis": "y"})
        self.assertEqual(hit.ghost, "lit:g_quartz_block_bottom")
        self.assertEqual(hit.dropped, [])
        self.assertEqual(block(hit.ghost)["components"]["minecraft:material_instances"]["*"]["texture"],
                         "ghost_quartz_block_bottom")

    def test_torch_mounts_and_unlit_material(self):
        model = paths.rp_dir() / "models/blocks/lit_torch.json"
        bones = json.loads(model.read_bytes())[GEOMETRY][0]["bones"]
        ground, wall = (bone["cubes"][0] for bone in bones)
        self.assertEqual(wall["uv"], ground["uv"])
        self.assertEqual(wall["pivot"][2], 7)
        self.assertEqual(wall["rotation"], [22.5, 0, 0])
        for name, (support, yaw) in product(
            ("torch", "redstone_torch", "unlit_redstone_torch", "soul_torch", "copper_torch"),
            (("north", 180), ("south", 0), ("east", 90), ("west", -90), ("top", 0), ("unknown", 0)),
        ):
            with self.subTest(name=name, support=support):
                hit = self.engine.resolve("minecraft:" + name, {"torch_facing_direction": support})
                self.assertEqual(hit.ghost, "lit:g_" + name)
                components = selected_components(block(hit.ghost), hit.states)
                self.assertEqual(components[GEOMETRY]["identifier"], "geometry.lit_torch")
                self.assertEqual(components.get(TRANSFORM, {}).get("rotation", [0, 0, 0]), [0, yaw, 0])
                top = "'top'" if name == "copper_torch" else "4"
                self.assertEqual(components[GEOMETRY]["bone_visibility"], {
                    "ground": f"q.block_state('lit:dir') == {top}",
                    "wall": f"q.block_state('lit:dir') != {top}",
                })
                self.assertEqual(hit.states["lit:dir"] == top.strip("'"), support in ("top", "unknown"))
                if name == "unlit_redstone_torch":
                    self.assertEqual(components["minecraft:material_instances"]["*"]["texture"], "ghost_rtorch_off")

    def test_standing_sign_rotation_for_each_wood(self):
        for path in BP.glob("g_*standing_sign.json"):
            name = path.stem.removeprefix("g_")
            for rotation in range(16):
                hit = self.engine.resolve("minecraft:" + name, {"ground_sign_direction": str(rotation)})
                self.assertEqual(hit.ghost, "lit:g_" + name)
                self.assertEqual(hit.states, {"lit:dir": str(rotation)})

    def test_fence_gate_axis_and_open_variant(self):
        labels = ("south", "west", "north", "east")
        yaws = (0, 90, 180, -90)
        names = {file.stem.removeprefix("g_") for file in BP.glob("g_*_fence_gate.json")}
        self.assertTrue({"crimson_fence_gate", "mangrove_fence_gate", "poplar_fence_gate"} <= names)
        for name, (direction, yaw), opened, in_wall in product(names, zip(labels, yaws), range(2), range(2)):
            with self.subTest(name=name, direction=direction, opened=opened, in_wall=in_wall):
                selected = self.from_source(name, {
                    "minecraft:cardinal_direction": direction,
                    "open_bit": str(opened),
                    "in_wall_bit": str(in_wall),
                })
                self.assertEqual(selected[TRANSFORM]["rotation"], [0, yaw, 0])
                self.assertEqual(selected[GEOMETRY], "geometry.lit_fence_gate" + ("_open" if opened else ""))

    def test_dropper_and_dispenser_six_facings(self):
        expected = [(90, 0, 0), (-90, 0, 0), (0, 180, 0), (0, 0, 0), (0, -90, 0), (0, 90, 0)]
        for name, (direction, rotation) in product(("dropper", "dispenser"), enumerate(expected)):
            with self.subTest(name=name, direction=direction):
                selected = self.from_source(name, {"facing_direction": str(direction)})
                self.assertEqual(tuple(selected[TRANSFORM]["rotation"]), rotation)

    def test_grindstone_horizontal_facings_for_each_attachment(self):
        yaws = (180, 90, 0, -90)
        pitches = {"standing": 0, "side": -90, "hanging": -180}
        for (direction, yaw), (attachment, pitch) in product(enumerate(yaws), pitches.items()):
            with self.subTest(direction=direction, attachment=attachment):
                selected = self.from_source("grindstone", {"direction": str(direction), "attachment": attachment})
                self.assertEqual(selected[TRANSFORM]["rotation"], [pitch, yaw, 0])

    def test_hopper_outlet_geometry_matches_facing(self):
        model_path = paths.rp_dir() / "models/blocks/lit_hopper_horizontal.json"
        models = {
            g["description"]["identifier"]: g for g in json.loads(model_path.read_bytes())[GEOMETRY]
        }
        for direction, origin in ((2, [-2, 4, -8]), (3, [-2, 4, 4]), (4, [4, 4, -2]), (5, [-8, 4, -2])):
            selected = self.from_source("hopper", {"facing_direction": str(direction)})
            outlet = models[selected[GEOMETRY]]["bones"][0]["cubes"][-1]
            self.assertEqual(outlet["origin"], origin, direction)
        self.assertEqual(self.from_source("hopper", {"facing_direction": "0"})[GEOMETRY], "geometry.lit_hopper")

    def test_trapdoor_east_west_in_each_model(self):
        for path in BP.glob("g_*trapdoor*.json"):
            definition = block(path.stem)
            expected = (180, 90, 0, -90) if path.stem.endswith("_open") else (0, -90, 180, 90)
            for direction, yaw in enumerate(expected):
                with self.subTest(ghost=path.stem, direction=direction):
                    selected = selected_components(definition, {"lit:dir": str(direction)})
                    self.assertEqual(selected[TRANSFORM]["rotation"], [0, yaw, 0])
                    self.assertEqual(selected[GEOMETRY], definition["components"][GEOMETRY])

    def test_repeater_east_west_with_each_delay_and_power(self):
        expected = {"south": 180, "west": 90, "north": 0, "east": 270}
        for (direction, yaw), delay, powered in product(expected.items(), range(4), range(2)):
            name = "powered_repeater" if powered else "unpowered_repeater"
            with self.subTest(name=name, direction=direction, delay=delay):
                selected = self.from_source(name, {
                    "minecraft:cardinal_direction": direction, "repeater_delay": str(delay)
                })
                self.assertEqual(selected[TRANSFORM]["rotation"], [0, yaw, 0])
                model = "geometry.lit_repeater" + (f"_d{delay}" if delay else "") + ("_on" if powered else "")
                self.assertEqual(selected[GEOMETRY], model)

    def test_lever_floor_ceiling_and_wall(self):
        expected = {
            "up_north_south": [0, 0, 0], "up_east_west": [0, 90, 0],
            "down_north_south": [180, 0, 0], "down_east_west": [180, 90, 0],
            "north": [-90, 0, 0], "south": [90, 0, 0], "east": [0, 0, -90], "west": [0, 0, 90],
        }
        for (face, rotation), active in product(expected.items(), range(2)):
            selected = self.from_source("lever", {"lever_direction": face, "open_bit": str(active)})
            self.assertEqual(selected[TRANSFORM]["rotation"], rotation, face)

    def test_comparator_east_west_in_both_modes_and_power_states(self):
        expected = {"south": 180, "west": 90, "north": 0, "east": 270}
        for name, (direction, yaw), subtract, powered in product(
            ("comparator", "powered_comparator", "unpowered_comparator"), expected.items(), range(2), range(2)
        ):
            selected = self.from_source(name, {
                "minecraft:cardinal_direction": direction,
                "output_subtract_bit": str(subtract),
                "output_lit_bit": str(powered),
            })
            self.assertEqual(selected[TRANSFORM]["rotation"], [0, yaw, 0], (name, direction, subtract, powered))
            model = "geometry.lit_comparator" + ("_sub" if subtract else "") + ("_on" if powered else "")
            self.assertEqual(selected[GEOMETRY], model)

    def test_rail_slopes_and_east_west_curves(self):
        yaws = (0, 90, 90, -90, 180, 0, 180, 90, 0, -90)
        for name in ("rail", "golden_rail", "detector_rail", "activator_rail"):
            for direction, active in product(range(10 if name == "rail" else 6), range(2)):
                selected = self.from_source(name, {"rail_direction": str(direction), "rail_data_bit": str(active)})
                self.assertEqual(selected[TRANSFORM]["rotation"], [0, yaws[direction], 0], (name, direction))

    def test_wall_buttons_east_west_when_pressed_and_released(self):
        expected = ([0, 0, 180], [0, 0, 0], [90, 180, 0], [90, 0, 0], [90, -90, 0], [90, 90, 0])
        for path in BP.glob("g_*_button.json"):
            name = path.stem.removeprefix("g_")
            for (direction, rotation), pressed in product(enumerate(expected), range(2)):
                selected = self.from_source(name, {"facing_direction": str(direction), "button_pressed_bit": str(pressed)})
                self.assertEqual(selected[TRANSFORM]["rotation"], rotation, (name, direction, pressed))

    def test_display_shelves_and_chiseled_bookshelf_east_west(self):
        expected = {"north": 0, "east": -90, "south": 180, "west": 90}
        for path in BP.glob("g_*_shelf.json"):
            name = path.stem.removeprefix("g_")
            for (direction, yaw), powered, mode in product(expected.items(), range(2), range(4)):
                selected = self.from_source(name, {
                    "minecraft:cardinal_direction": direction, "powered_bit": str(powered),
                    "powered_shelf_type": str(mode),
                })
                self.assertEqual(selected[TRANSFORM]["rotation"], [0, yaw, 0], (name, direction))
        for (direction, yaw), books in product(enumerate((180, 90, 0, -90)), (0, 23, 63)):
            selected = self.from_source("chiseled_bookshelf", {"direction": str(direction), "books_stored": str(books)})
            self.assertEqual(selected[TRANSFORM]["rotation"], [0, yaw, 0], (direction, books))

    def test_scaffolding_model_and_stability(self):
        for stability in range(8):
            hit = self.engine.resolve("minecraft:scaffolding", {"stability": str(stability)})
            self.assertEqual((hit.ghost, hit.states), ("lit:g_scaffolding", {"lit:stability": str(stability)}))
        components = block("g_scaffolding")["components"]
        geometry = components[GEOMETRY]
        self.assertEqual(geometry["bone_visibility"], {"braces": "q.block_state('lit:stability') > 0"})
        model_file = paths.rp_dir() / "models/blocks/lit_missing_scaffolding.json"
        model = json.loads(model_file.read_bytes())[GEOMETRY][0]
        self.assertEqual(geometry["identifier"], model["description"]["identifier"])
        frame, braces = model["bones"]
        self.assertEqual((frame["name"], len(frame["cubes"])), ("frame", 5))
        self.assertEqual((braces["name"], len(braces["cubes"])), ("braces", 4))
        platform = frame["cubes"][0]
        self.assertEqual((platform["origin"], platform["size"]), ([-8, 14, -8], [16, 2, 16]))
        self.assertNotIn("down", platform["uv"])
        self.assertEqual(platform["uv"]["up"]["material_instance"], "top")
        self.assertTrue(all(face["material_instance"] == "bottom"
                            for piece in braces["cubes"] for face in piece["uv"].values()))

    def test_observer_east_west_and_vertical(self):
        rotations = {
            "down": [-90, 0, 0], "up": [90, 0, 0], "north": [0, 0, 0], "south": [0, 180, 0],
            "west": [0, 90, 0], "east": [0, -90, 0],
        }
        for facing, rotation in rotations.items():
            selected = self.from_source("observer", {"minecraft:facing_direction": facing})
            self.assertEqual(selected[TRANSFORM]["rotation"], rotation, facing)

        model = paths.rp_dir() / "models/blocks/lit_observer.json"
        uv = json.loads(model.read_bytes())[GEOMETRY][0]["bones"][0]["cubes"][0]["uv"]
        self.assertEqual({face: props["uv_rotation"] for face, props in uv.items() if "uv_rotation" in props},
                         {"down": 180})

    def test_ladder_uses_wall_sign_direction_and_attachment_side(self):
        model = paths.rp_dir() / "models/blocks/lit_ladder.json"
        geometry = json.loads(model.read_bytes())[GEOMETRY][0]
        panel, = geometry["bones"][0]["cubes"]
        sign_model = paths.rp_dir() / "models/blocks/lit_missing_wall_sign.json"
        sign_panel = json.loads(sign_model.read_bytes())[GEOMETRY][0]["bones"][0]["cubes"][0]
        self.assertGreater(panel["origin"][2], sign_panel["origin"][2])
        self.assertLessEqual(panel["origin"][2] + panel["size"][2], 8)
        self.assertEqual(set(panel["uv"]), {"north", "south"})
        for facing in range(2, 6):
            with self.subTest(facing=facing):
                source = {"facing_direction": str(facing)}
                ladder = self.from_source("ladder", source)
                sign = self.from_source("wall_sign", source)
                self.assertEqual(ladder[GEOMETRY], geometry["description"]["identifier"])
                self.assertEqual(ladder.get(TRANSFORM, {"rotation": [0, 0, 0]})["rotation"],
                                 sign[TRANSFORM]["rotation"])

    def test_crafter_east_west_and_vertical_roll(self):
        rotations = {
            "north_up": [0, 0, 0], "east_up": [0, -90, 0], "south_up": [0, 180, 0], "west_up": [0, 90, 0],
            "up_north": [90, 0, 0], "up_east": [90, 90, 0], "up_south": [90, 180, 0], "up_west": [90, -90, 0],
            "down_north": [-90, 0, 0], "down_east": [-90, 90, 0],
            "down_south": [-90, 180, 0], "down_west": [-90, -90, 0],
        }
        for (facing, rotation), triggered, crafting in product(rotations.items(), range(2), range(2)):
            selected = self.from_source("crafter", {
                "orientation": facing, "triggered_bit": str(triggered), "crafting": str(crafting),
            })
            self.assertEqual(selected[TRANSFORM]["rotation"], rotation, facing)

    def test_sensor_lectern_and_lightning_rod_directions(self):
        for facing, yaw in {"north": 180, "east": 90, "south": 0, "west": -90}.items():
            for phase in range(3):
                selected = self.from_source("calibrated_sculk_sensor", {
                    "minecraft:cardinal_direction": facing, "sculk_sensor_phase": str(phase),
                })
                self.assertEqual(selected[TRANSFORM]["rotation"], [0, yaw, 0], facing)
            selected = self.from_source("lectern", {"minecraft:cardinal_direction": facing})
            self.assertEqual(selected[TRANSFORM]["rotation"], [0, yaw, 0], facing)
        rods = [f.stem.removeprefix("g_") for f in BP.glob("g_*lightning_rod.json")]
        rotations = ([180, 0, 0], [0, 0, 0], [-90, 0, 0], [90, 0, 0], [0, 0, 90], [0, 0, -90])
        for rod, (direction, rotation), powered in product(rods, enumerate(rotations), range(2)):
            selected = self.from_source(rod, {"facing_direction": str(direction), "powered_bit": str(powered)})
            self.assertEqual(selected[TRANSFORM]["rotation"], rotation, (rod, direction))

    def test_dripleaf_variants_share_the_flat_model(self):
        for name in ("big_dripleaf", "big_dripleaf_stem", "small_dripleaf_block", "small_dripleaf"):
            hit = self.engine.resolve(name, {
                "minecraft:cardinal_direction": "west", "big_dripleaf_tilt": "full_tilt", "upper_block_bit": "1",
            })
            self.assertEqual((hit.ghost, hit.states), ("lit:g_big_dripleaf", {"lit:dir": "west"}))
            self.assertEqual(block(hit.ghost)["components"][GEOMETRY], "geometry.lit_round2_big_dripleaf")
