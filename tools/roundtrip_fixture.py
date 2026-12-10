"""生成隔离服漏斗与熔炉回归蓝图；每种状态使用独立格。"""
import gzip
import struct
import sys
from pathlib import Path

from lit_tools.gen_piston_fixture import Nbt, bits_for_palette


def hopper_furnace():
    palette = []
    for block in ('hopper', 'furnace', 'blast_furnace', 'smoker'):
        faces = ('north', 'east', 'south', 'west')
        power = 'enabled' if block == 'hopper' else 'lit'
        if block == 'hopper':
            faces += ('down',)
        palette.extend((f'minecraft:{block}', {'facing': face, power: value})
                       for face in faces for value in ('false', 'true'))
    return palette


def stairs_slabs():
    palette = [('minecraft:oak_stairs', {'facing': face, 'half': half, 'shape': 'straight', 'waterlogged': wet})
               for face in ('north', 'east', 'south', 'west') for half in ('bottom', 'top')
               for wet in ('false', 'true')]
    palette.extend(('minecraft:oak_slab', {'type': kind, 'waterlogged': wet})
                   for kind in ('bottom', 'top', 'double') for wet in ('false', 'true')
                   if kind != 'double' or wet == 'false')
    return palette


def stair_corners():
    return [('minecraft:oak_stairs', {'facing': face, 'half': half, 'shape': shape, 'waterlogged': wet})
            for face in ('north', 'east', 'south', 'west') for half in ('bottom', 'top')
            for shape in ('inner_left', 'inner_right', 'outer_left', 'outer_right')
            for wet in ('false', 'true')]


def trapdoors():
    return [('minecraft:oak_trapdoor', {'facing': face, 'half': half, 'open': opened,
                                       'powered': 'false', 'waterlogged': wet})
            for face in ('north', 'east', 'south', 'west') for half in ('bottom', 'top')
            for opened in ('false', 'true') for wet in ('false', 'true')]


def leaves():
    return [(f'minecraft:{wood}_leaves', {'persistent': state})
            for wood in ('oak', 'cherry') for state in ('false', 'true')]


def pillars():
    return [(f'minecraft:{name}', {'axis': axis})
            for name in ('oak_log', 'cherry_log', 'stripped_oak_log', 'oak_wood',
                         'quartz_pillar', 'purpur_pillar', 'basalt', 'polished_basalt', 'hay_block', 'bone_block')
            for axis in ('x', 'y', 'z')]


def walls():
    faces = ('east', 'north', 'south', 'west')
    return [(f'minecraft:{name}', {**dict(zip(faces, connections)), 'up': post, 'waterlogged': wet})
            for name in ('cobblestone_wall', 'mossy_cobblestone_wall')
            for connections, post in [(('none',) * 4, 'true'), (('low', 'none', 'none', 'low'), 'false'),
                                       (('none', 'tall', 'low', 'none'), 'true'),
                                       (('low', 'tall', 'low', 'tall'), 'true')]
            for wet in ('false', 'true')]


def connected_walls(tall=False):
    height, post = ('tall', 'true') if tall else ('low', 'false')
    return [(f'minecraft:{name}', {'east': height, 'north': 'none', 'south': 'none',
                                    'west': height, 'up': post, 'waterlogged': wet})
            for name in ('cobblestone_wall', 'mossy_cobblestone_wall') for wet in ('false', 'true')]


def corner_walls():
    return [(f'minecraft:{name}', {'east': 'low', 'north': 'none', 'south': 'low',
                                    'west': 'none', 'up': 'true', 'waterlogged': wet})
            for name in ('cobblestone_wall', 'mossy_cobblestone_wall') for wet in ('false', 'true')]


def visual_models():
    fixtures = trapdoors() + [row for row in hopper_furnace() if row[0] != 'minecraft:hopper']
    fixtures.extend((f'minecraft:{name}', {'facing': face, 'waterlogged': 'false',
                                              **({'type': 'single'} if name != 'ender_chest' else {})})
                    for name in ('chest', 'trapped_chest', 'ender_chest')
                    for face in ('north', 'east', 'south', 'west'))
    return fixtures


def build(matrix='hopper-furnace') -> bytes:
    cases = {'hopper-furnace': hopper_furnace, 'stairs-slabs': stairs_slabs,
             'stair-corners': stair_corners, 'trapdoors': trapdoors, 'leaves': leaves, 'pillars': pillars, 'walls': walls,
             'connected-walls': connected_walls, 'tall-walls': lambda: connected_walls(tall=True),
             'corner-walls': corner_walls, 'visual-models': visual_models,
             'flat-rails': lambda: [('minecraft:rail', {'shape': shape, 'waterlogged': 'false'})
                                    for shape in ('north_south', 'east_west')],
             'wet-rails': lambda: [('minecraft:rail', {'shape': shape, 'waterlogged': 'true'})
                                   for shape in ('north_south', 'east_west')],
             'shaped-rails': lambda: [('minecraft:rail', {'shape': shape, 'waterlogged': wet})
                                      for shape in ('ascending_east', 'ascending_west', 'ascending_north',
                                                    'ascending_south', 'south_east', 'south_west',
                                                    'north_west', 'north_east') for wet in ('false', 'true')],
             'powered-rails': lambda: [('minecraft:powered_rail', {'shape': shape, 'powered': power, 'waterlogged': wet})
                                       for shape in ('north_south', 'east_west') for power in ('false', 'true')
                                       for wet in ('false', 'true')]}
    palette = [('minecraft:air', {}), *cases[matrix]()]
    indices = [0, 0] + [item for i in range(1, len(palette)) for item in (i, 0)]
    if matrix in ('connected-walls', 'tall-walls'):
        support = len(palette)
        palette.append(('minecraft:stone', {}))
        indices[1::2] = [support] * (len(indices) // 2)
    size = (len(indices), 1, 1)
    if matrix == 'corner-walls':
        support = len(palette)
        palette.append(('minecraft:stone', {}))
        # 每组宽四格，避免另一组的石块变成西侧邻居。
        width = 4 * (support - 1)
        size = (width, 1, 2)
        indices = [0] * (2 * width)
        for i in range(support - 1):
            x = 4 * i + 1
            indices[x] = i + 1
            indices[x + 1] = support
            indices[width + x] = support
    if matrix == 'shaped-rails':
        support = len(palette)
        palette.append(('minecraft:stone', {}))
        width = 4 * (support - 1)
        size = (width, 1, 3)
        indices = [0] * (3 * width)
        steps = {'east': 1, 'west': -1, 'north': -width, 'south': width}
        for i, (_, props) in enumerate(palette[1:support]):
            center = width + 4 * i + 1
            indices[center] = i + 1
            if props['shape'].startswith('ascending_'):
                indices[center + steps[props['shape'].removeprefix('ascending_')]] = support
    bits = bits_for_palette(len(palette))
    stream = sum(value << (i * bits) for i, value in enumerate(indices))
    words = []
    for offset in range(0, len(indices) * bits, 64):
        word = (stream >> offset) & ((1 << 64) - 1)
        words.append(word - (1 << 64) if word >= (1 << 63) else word)
    nbt = Nbt()
    nbt.compound('')
    nbt.int('Version', 6)
    nbt.int('MinecraftDataVersion', 3953)
    nbt.compound('Metadata')
    nbt.string('Name', matrix + '-roundtrip')
    nbt.int3('EnclosingSize', *size)
    nbt.int('TotalBlocks', sum(index != 0 for index in indices))
    nbt.end()
    nbt.compound('Regions')
    nbt.compound('main')
    nbt.int3('Position', 0, 0, 0)
    nbt.int3('Size', *size)
    nbt.tag(Nbt.TAG_LIST, 'BlockStatePalette')
    nbt.buf.append(Nbt.TAG_COMPOUND)
    nbt.buf += struct.pack('>i', len(palette))
    for name, properties in palette:
        nbt.string('Name', name)
        if properties:
            nbt.compound('Properties')
            for key, value in properties.items():
                nbt.string(key, value)
            nbt.end()
        nbt.end()
    nbt.long_array('BlockStates', words)
    nbt.empty_list('TileEntities')
    nbt.empty_list('Entities')
    for _ in range(3):
        nbt.end()
    return gzip.compress(bytes(nbt.buf), mtime=0)


if __name__ == '__main__':
    with Path(sys.argv[1]).open('xb') as out:
        out.write(build(sys.argv[2]) if len(sys.argv) > 2 else build())
