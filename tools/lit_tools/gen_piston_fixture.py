"""生成活塞投影测例，覆盖普通、黏性、伸出和缩回状态。"""

from __future__ import annotations

import gzip
import json
import struct
from pathlib import Path

HERE = Path(__file__).resolve()
PROJECT = HERE.parents[2]
OUT = PROJECT / "tests" / "fixtures" / "piston.litematic"

SIZE = (6, 4, 2)

BLOCKS = [
    *[(x, 0, z, "minecraft:stone", {}) for x in range(SIZE[0]) for z in range(SIZE[2])],
    (1, 1, 0, "minecraft:piston", {"facing": "north", "extended": "false"}),
    (3, 1, 0, "minecraft:piston", {"facing": "east", "extended": "false"}),
    (5, 1, 0, "minecraft:sticky_piston", {"facing": "up", "extended": "false"}),
    (1, 2, 0, "minecraft:piston", {"facing": "up", "extended": "true"}),
    (1, 3, 0, "minecraft:piston_head", {"facing": "up", "type": "normal", "short": "false"}),
    (3, 2, 1, "minecraft:sticky_piston", {"facing": "north", "extended": "true"}),
    (3, 2, 0, "minecraft:piston_head", {"facing": "north", "type": "sticky", "short": "false"}),
    (5, 2, 1, "minecraft:piston", {"facing": "down", "extended": "true"}),
    (5, 1, 1, "minecraft:piston_head", {"facing": "down", "type": "normal", "short": "false"}),
]


class Nbt:
    """最小 NBT 写入器（大端，Litematica 口径）。"""

    TAG_END = 0
    TAG_BYTE = 1
    TAG_SHORT = 2
    TAG_INT = 3
    TAG_LONG = 4
    TAG_FLOAT = 5
    TAG_DOUBLE = 6
    TAG_BYTE_ARRAY = 7
    TAG_STRING = 8
    TAG_LIST = 9
    TAG_COMPOUND = 10
    TAG_INT_ARRAY = 11
    TAG_LONG_ARRAY = 12

    def __init__(self) -> None:
        self.buf = bytearray()

    def _name(self, name: str | None) -> None:
        if name is None:
            return
        data = name.encode("utf-8")
        self.buf += struct.pack(">H", len(data))
        self.buf += data

    def tag(self, tag_type: int, name: str | None) -> None:
        self.buf.append(tag_type)
        self._name(name)

    def string(self, name: str, value: str) -> None:
        self.tag(self.TAG_STRING, name)
        data = value.encode("utf-8")
        self.buf += struct.pack(">H", len(data)) + data

    def int(self, name: str, value: int) -> None:
        self.tag(self.TAG_INT, name)
        self.buf += struct.pack(">i", value)

    def compound(self, name: str) -> None:
        self.tag(self.TAG_COMPOUND, name)

    def end(self) -> None:
        self.buf.append(self.TAG_END)

    def int3(self, name: str, x: int, y: int, z: int) -> None:
        self.compound(name)
        self.int("x", x)
        self.int("y", y)
        self.int("z", z)
        self.end()

    def empty_list(self, name: str) -> None:
        self.tag(self.TAG_LIST, name)
        self.buf.append(self.TAG_END)
        self.buf += struct.pack(">i", 0)

    def long_array(self, name: str, values: list[int]) -> None:
        self.tag(self.TAG_LONG_ARRAY, name)
        self.buf += struct.pack(">i", len(values))
        for v in values:
            self.buf += struct.pack(">q", v)


def bits_for_palette(n: int) -> int:
    bits = 2
    while (1 << bits) < n:
        bits += 1
    if n > 256 and bits < 9:
        bits = 9
    if n > 512 and bits < 10:
        bits = 10
    return bits


def entry_key(name: str, props: dict[str, str]) -> tuple[str, tuple[tuple[str, str], ...]]:
    return (name, tuple(sorted((k, str(v)) for k, v in props.items())))


def build_palette() -> list[tuple[str, tuple[tuple[str, str], ...]]]:
    palette: list[tuple[str, tuple[tuple[str, str], ...]]] = [entry_key("minecraft:air", {})]
    for _, _, _, name, props in BLOCKS:
        key = entry_key(name, props)
        if key not in palette:
            palette.append(key)
    return palette


def encode_block_states(palette: list[tuple[str, tuple[tuple[str, str], ...]]]) -> list[int]:
    index_of = {entry: i for i, entry in enumerate(palette)}
    grid = [index_of[entry_key("minecraft:air", {})]] * (SIZE[0] * SIZE[1] * SIZE[2])
    for x, y, z, name, props in BLOCKS:
        idx = (y * SIZE[2] + z) * SIZE[0] + x
        grid[idx] = index_of[entry_key(name, props)]

    bits = bits_for_palette(len(palette))
    total_bits = len(grid) * bits
    longs = [0] * ((total_bits + 63) // 64)
    for i, value in enumerate(grid):
        bit = i * bits
        li = bit // 64
        off = bit % 64
        longs[li] |= (value << off) & 0xFFFFFFFFFFFFFFFF
        if off + bits > 64:
            longs[li + 1] |= value >> (64 - off)
    return longs


def main() -> int:
    palette = build_palette()
    longs = encode_block_states(palette)

    nbt = Nbt()
    nbt.compound("")
    nbt.int("Version", 6)
    nbt.int("MinecraftDataVersion", 3953)

    nbt.compound("Metadata")
    nbt.string("Name", "piston")
    nbt.string("Author", "LitematicaBE")
    nbt.string("Description", "Piston projection fixture: retracted and extended bases, normal and sticky heads")
    nbt.int3("EnclosingSize", *SIZE)
    nbt.int("RegionCount", 1)
    nbt.int("TotalBlocks", len(BLOCKS))
    nbt.int("TotalVolume", SIZE[0] * SIZE[1] * SIZE[2])
    nbt.end()

    nbt.compound("Regions")
    nbt.compound("main")
    nbt.int3("Position", 0, 0, 0)
    nbt.int3("Size", *SIZE)

    nbt.tag(Nbt.TAG_LIST, "BlockStatePalette")
    nbt.buf.append(Nbt.TAG_COMPOUND)
    nbt.buf += struct.pack(">i", len(palette))
    for name, props in palette:
        nbt.string("Name", name)
        if props:
            nbt.compound("Properties")
            for key, value in props:
                nbt.string(key, value)
            nbt.end()
        nbt.end()

    nbt.long_array("BlockStates", longs)
    nbt.empty_list("TileEntities")
    nbt.empty_list("Entities")
    nbt.end()  # main
    nbt.end()  # Regions
    nbt.end()  # root

    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_bytes(gzip.compress(bytes(nbt.buf), mtime=0))

    report = {
        "file": str(OUT.relative_to(PROJECT)),
        "size": OUT.stat().st_size,
        "palette": len(palette),
        "bits": bits_for_palette(len(palette)),
        "longs": len(longs),
        "blocks": [
            {"x": x, "y": y, "z": z, "name": name, "properties": props}
            for x, y, z, name, props in BLOCKS
        ],
    }
    print(json.dumps(report, ensure_ascii=False, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
