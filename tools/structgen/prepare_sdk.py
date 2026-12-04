"""校验锁定的 StructGen SDK 和运行期表，准备不含 miniz 的链接副本。"""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


VERSION = "1.0.1"
COMMIT = "827c4aa678011470653ec999517527179f00641f"
RELEASE_URL = f"https://github.com/Cascatelle/StructGen/releases/tag/v{VERSION}"
ARCHIVE_SHA256 = "dff3a85fe5a1316dbc75f83510649642ac468e16d7a88e57254dbfcdc4cb49ca"
HEADERS_SHA256 = "9a1f434b6736e46855964445d6b3f743970d189729f46f44336d8796ed927d26"
DATA_SHA256 = {
    "bedrock_states.json": "fddf38862af43c4c94cf63b961d18eee4b08cc23f4073997862d60d781c30db0",
    "blockmap.json": "6325ff979eba65dd80ae74250a15f74030c676a5b23e38d6f334b9e36ab3886c",
    "j2b_states.json": "1c29fdba7380fa88c312a99339065e506b1477f5eff6084a90a759d31f479f5c",
    "state_families.json": "73a8d989ce6c20635d4c7b21057a6b3a6cd7bc79bc8a5a8cb1d5d74ba0758caa",
}
WOOL_COLORS = (
    "black", "blue", "brown", "cyan", "gray", "green", "light_blue", "light_gray",
    "lime", "magenta", "orange", "pink", "purple", "red", "white", "yellow",
)
MINIZ_MEMBER = r"build\.objs\StructGen\windows\x64\release\third_party\miniz\miniz.c.obj"


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def require(value, detail):
    if not value:
        raise ValueError(detail)


def checked_archive(sdk):
    require((sdk / "VERSION").read_text(encoding="utf-8").strip() == VERSION, "VERSION 不符")
    build = (sdk / "BUILD.txt").read_text(encoding="utf-8").splitlines()
    require(f"Commit: {COMMIT}" in build, "BUILD.txt 源码提交不符")
    include = sdk / "include"
    headers = {p.relative_to(include).as_posix(): sha256(p.read_bytes()) for p in include.rglob("*.h")}
    manifest = "".join(f"{name}={headers[name]}\n" for name in sorted(headers))
    require(sha256(manifest.encode()) == HEADERS_SHA256, "公共头文件指纹不符")
    # 旧工作区已修改 StructGen.lib；只有匹配发布指纹的原始归档才可用。
    for name in ("StructGen.lib", "StructGen.original.lib"):
        candidate = sdk / name
        if candidate.is_file():
            data = candidate.read_bytes()
            if sha256(data) == ARCHIVE_SHA256:
                return data
    raise ValueError("找不到与官方发布指纹匹配的 StructGen.lib")


def verify_tables(sdk, runtime):
    for filename, digest in DATA_SHA256.items():
        base = (sdk / "data" / "blockmap" / filename).read_bytes()
        require(sha256(base) == digest, f"发布版数据指纹不符：{filename}")
        expected = json.loads(base)
        actual = json.loads((runtime / filename).read_bytes())
        if filename == "blockmap.json":
            expected["nameMap"]["minecraft:piston_head"] = ["minecraft:piston_arm_collision", "exe"]
            for color in WOOL_COLORS:
                name = f"minecraft:{color}_wool_stairs"
                expected["nameMap"][name] = [name, "brarchive"]
        if filename == "state_families.json":
            piston = actual["families"].get("piston")
            payload = json.dumps(piston, sort_keys=True, ensure_ascii=False, separators=(",", ":"))
            require(sha256(payload.encode()) == "c0995bd1edf26fead442c63c72fe2e8618c8a174e675269ce8f00e6d6ed11e48",
                    "PistonAB 试验用 piston 族规则不符")
            expected["families"]["piston"] = piston
            trapdoor = expected["families"]["trapdoor"]
            del trapdoor["schema"]["minecraft:cardinal_direction"]
            trapdoor["schema"]["direction"] = {"type": "int", "domain": ["0", "1", "2", "3"]}
            trapdoor["java"]["facing"] = {"to": "direction", "map": {"east": 0, "west": 1, "south": 2, "north": 3}}
            trapdoor["evidence"] = "BDS 26.60.6 Probe：活板门用 direction=0/1/2/3（东/西/南/北）、open_bit 和 upside_down_bit；含水使用附加层，不是主层状态"
            shapes = ("north_south", "east_west", "ascending_east", "ascending_west", "ascending_north",
                      "ascending_south", "south_east", "south_west", "north_west", "north_east")
            expected["families"]["rail"] = {"match": ["rail"], "java": {
                "shape": {"to": "rail_direction", "map": dict(zip(shapes, range(len(shapes))))},
                "waterlogged": {"drop": True},
            }}
            expected["families"]["signal_rail"] = {"match": ["powered_rail", "detector_rail", "activator_rail"], "java": {
                "shape": {"to": "rail_direction", "map": dict(zip(shapes[:6], range(6)))},
                "powered": {"to": "rail_data_bit", "map": {"false": 0, "true": 1}},
                "waterlogged": {"drop": True},
            }}
            expected["families"]["hopper"] = {"match": ["hopper"], "java": {
                "facing": {"to": "facing_direction", "map": {"down": 0, "north": 2, "south": 3, "west": 4, "east": 5}},
                "enabled": {"to": "toggle_bit", "map": {"true": 0, "false": 1}},
            }}
            expected["families"]["furnace"] = {"match": ["furnace", "blast_furnace", "smoker"], "java": {
                "facing": {"to": "minecraft:cardinal_direction"}, "lit": {"drop": True},
            }}
        require(actual == expected, f"运行期表与锁定发布数据及本地覆盖不符：{filename}")


def prepare_archive(data, destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=destination.parent) as tmp:
        archive = Path(tmp) / destination.name
        archive.write_bytes(data)

        def members():
            return subprocess.check_output(["llvm-ar", "t", str(archive)], text=True).splitlines()

        original = members()
        require(original.count(MINIZ_MEMBER) == 1, "发布归档内的 miniz 对象不唯一或路径不符")
        subprocess.run(["llvm-ar", "dP", str(archive), MINIZ_MEMBER], check=True)
        require(members() == [member for member in original if member != MINIZ_MEMBER],
                "裁剪归档时发生非预期成员变化")
        if not destination.is_file() or destination.read_bytes() != archive.read_bytes():
            archive.replace(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("runtime", type=Path)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    try:
        data = checked_archive(args.sdk)
        verify_tables(args.sdk, args.runtime)
        prepare_archive(data, args.archive)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"StructGen v{VERSION}: {error}\n官方 SDK：{RELEASE_URL}\n")
    print(f"[StructGen] v{VERSION} {COMMIT[:7]}: SDK + runtime tables verified; miniz external")


if __name__ == "__main__":
    main()
