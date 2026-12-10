import json
from itertools import product
from pathlib import Path
import re
import struct
import unittest

ROOT = Path(__file__).resolve().parents[1] / 'resources' / 'addon'
BP = ROOT / 'LitematicaBE_BP' / 'blocks'
RP = ROOT / 'LitematicaBE_RP'
DIRECTIONS = ('north', 'east', 'south', 'west')
FACES = (*DIRECTIONS, 'up', 'down')
GEOMETRY = 'minecraft:geometry'
MATERIALS = 'minecraft:material_instances'
STATE_TEST = re.compile(r"q\.block_state\('([^']+)'\) == (?:'([^']+)'|([01]))")


def load(path):
    return json.loads(path.read_bytes())


def select(block, **states):
    result = block['components'].copy()
    for row in block['permutations']:
        tests = [STATE_TEST.fullmatch(s) for s in row['condition'].split(' && ')]
        if all(states[m[1]] == (m[2] if m[2] is not None else int(m[3])) for m in tests):
            result.update(row['components'])
    return result


class FurnaceChestGhostTests(unittest.TestCase):
    def setUp(self):
        self.terrain = load(RP / 'textures' / 'terrain_texture.json')['texture_data']

    def bundled_texture(self, key, dimension):
        self.assertTrue(key.startswith('ghost_'))
        path = self.terrain[key]['textures']
        self.assertEqual(path, 'textures/blocks/ghost/' + key)
        png = (RP / (path + '.png')).read_bytes()
        self.assertEqual(png[:8], b'\x89PNG\r\n\x1a\n')
        self.assertEqual(struct.unpack('>II', png[16:24]), (dimension, dimension))

    def model(self, identifier):
        result = load(RP / 'models' / 'blocks' / (identifier.removeprefix('geometry.') + '.json'))[GEOMETRY][0]
        self.assertEqual(result['description']['identifier'], identifier)
        return result

    def test_all_furnace_faces_directions_and_lit_states(self):
        for kind, ghost in [('furnace', 'furnace_front'), ('blast_furnace', 'blast_furnace_top'), ('smoker', 'smoker_top')]:
            block = load(BP / f'g_{ghost}.json')['minecraft:block']
            self.assertEqual(block['description']['states'], {'lit:dir': list(DIRECTIONS), 'lit:lit': [False, True]})
            for direction, lit in product(DIRECTIONS, (False, True)):
                with self.subTest(kind=kind, direction=direction, lit=lit):
                    components = select(block, **{'lit:dir': direction, 'lit:lit': lit})
                    cube, = self.model(components[GEOMETRY])['bones'][0]['cubes']
                    self.assertEqual(cube['size'], [16, 16, 16])
                    self.assertEqual(set(cube['uv']), set(FACES))
                    for face in FACES:
                        material = components[MATERIALS][cube['uv'][face]['material_instance']]
                        expected = '_side'
                        if face == direction:
                            expected = '_front_on' if lit else '_front'
                        elif face == 'up' or face == 'down':
                            expected = '_bottom' if face == 'down' and kind == 'smoker' else '_top'
                        self.assertEqual(material['texture'], f'ghost_{kind}{expected}')
                        self.assertEqual(material['render_method'], 'blend')
                        self.bundled_texture(material['texture'], 16)

    def test_closed_chest_geometry_and_distinct_atlases(self):
        for kind in ('chest', 'trapped_chest', 'ender_chest'):
            block = load(BP / f'g_{kind}.json')['minecraft:block']
            self.assertEqual(block['description']['states'], {'lit:dir': list(DIRECTIONS)})
            for direction, angle in zip(DIRECTIONS, (0, 90, 180, -90), strict=True):
                components = select(block, **{'lit:dir': direction})
                self.assertEqual(components.get('minecraft:transformation', {}).get('rotation', [0, 0, 0]), [0, angle, 0])
                self.assertFalse(components['minecraft:collision_box'])
                self.assertEqual(components[MATERIALS]['*']['texture'], 'ghost_' + kind)
                self.bundled_texture('ghost_' + kind, 64)
                bones = self.model(components[GEOMETRY])['bones']
                self.assertEqual([bone['name'] for bone in bones], ['body', 'lid', 'latch'])
                for bone, size, hidden in zip(bones, ([14, 10, 14], [14, 5, 14], [2, 4, 1]), ('up', 'down', 'south'), strict=True):
                    cube, = bone['cubes']
                    self.assertEqual(cube['size'], size)
                    self.assertEqual(set(cube['uv']), set(FACES) - {hidden})
                    for uv in cube['uv'].values():
                        self.assertEqual(uv['material_instance'], '*')
                        for start, extent in zip(uv['uv'], uv['uv_size'], strict=True):
                            self.assertTrue(0 <= start <= 64 and 0 <= start + extent <= 64)
