"""生成楼梯拐角 BP/RP。运行 `python -m lit_tools.stair_corners`（PYTHONPATH=tools）。

形状取自 Java 1.21.11 的 stairs / inner_stairs / outer_stairs 与 oak_stairs
blockstate；用 SG 的 facing / half / shape 映射对齐既有直梯。RP 模型空间 +X
对应世界西，+Z 对应南；直梯不额外旋转时 facing=west。上下半只镜像 Y，
不互换左右。测试可使用 STRUCTGEN_JAVA_JAR 直接逐状态复核缓存资产。
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path

from . import paths


STRAIGHT = "geometry.lit_stairs"
SANDSTONE_STRAIGHT = "geometry.lit_fixed_sandstone_stairs"
CORNER = "lit:corner"
CORNERS = ("none", "inner_left", "inner_right", "outer_left", "outer_right")
BLOCK_SIZE = 16  # RP 像素
HALF = BLOCK_SIZE // 2
DIR_YAWS = (180, 0, 90, 270)  # 修正原位南北互换，lit:dir 仍为 east / west / south / north。
LEGACY_DIR_YAWS = (180, 0, 270, 90)


def model_id(corner: str, upside: bool, base: str = STRAIGHT) -> str:
    return base + (f"_{corner}" if corner != "none" else "") + ("_up" if upside else "")


def read_json(path: Path) -> dict:
    return json.loads(path.read_bytes())


def encode_json(value: dict, original: bytes = b"") -> bytes:
    result = json.dumps(value, ensure_ascii=False, indent=2)
    if not original or original.endswith(b"\n"):
        result += "\n"
    if b"\r\n" in original:
        result = result.replace("\n", "\r\n")
    return result.encode("utf-8")


def condition(state: str, value: int | str) -> str:
    return f"q.block_state('{state}') == {value!r}"


def transform(yaw: int) -> dict:
    return {"minecraft:transformation": {"rotation": [0, yaw, 0], "scale": [1, 1, 1], "translation": [0, 0, 0]}}


def straight_permutations(combined: bool, base: str = STRAIGHT, *, yaws=DIR_YAWS) -> list[dict]:
    rows = []
    for upside in range(2 if combined else 1):
        for direction, yaw in enumerate(yaws):
            test = condition("lit:dir", direction)
            components = transform(yaw)
            if combined:
                test = condition("lit:upside", upside) + " && " + test
                components["minecraft:geometry"] = model_id("none", bool(upside), base)
            rows.append({"condition": test, "components": components})
    return rows


def corner_permutations(combined: bool, fixed_upside: bool, base: str = STRAIGHT) -> list[dict]:
    rows = []
    for upside in range(2) if combined else (int(fixed_upside),):
        for corner in CORNERS[1:]:
            test = condition(CORNER, corner)
            if combined:
                test = condition("lit:upside", upside) + " && " + test
            rows.append({"condition": test, "components": {"minecraft:geometry": model_id(corner, bool(upside), base)}})
    return rows


def patched_block(document: dict, path: Path) -> dict | None:
    block = document["minecraft:block"]
    states = block["description"].get("states", {})
    if "lit:dir" not in states:
        return None
    combined = "lit:upside" in states
    fixed_upside = path.stem.endswith("_up")
    domain = {"values": {"min": 0, "max": 3}}
    expected_states = {"lit:dir": domain}
    if combined:
        expected_states["lit:upside"] = {"values": {"min": 0, "max": 1}}
    base = SANDSTONE_STRAIGHT if "_sandstone_stairs" in path.stem else STRAIGHT
    straight = straight_permutations(combined, base)
    legacy = straight_permutations(combined, base, yaws=LEGACY_DIR_YAWS)
    overlays = corner_permutations(combined, fixed_upside, base)
    if (
        {key: value for key, value in states.items() if key != CORNER} != expected_states
        or block["components"]["minecraft:geometry"] != model_id("none", fixed_upside, base)
        or block["permutations"] not in (straight, straight + overlays, legacy, legacy + overlays)
        or (combined and fixed_upside)
    ):
        raise ValueError(f"未知的直梯 BP 布局：{path}")
    states[CORNER] = list(CORNERS)
    block["permutations"] = straight + overlays
    return document


def corner_geometry(models: Path, corner: str, upside: bool) -> dict:
    geo = read_json(models / f"{model_id('none', upside).removeprefix('geometry.')}.json")
    description = geo["minecraft:geometry"][0]
    description["description"]["identifier"] = model_id(corner, upside)
    cubes = description["bones"][0]["cubes"]
    base, step = cubes
    step_y = 0 if upside else HALF
    if step["origin"] != [0, step_y, -HALF] or step["size"] != [HALF, HALF, BLOCK_SIZE]:
        raise ValueError("直梯 RP 的台阶坐标已变更")
    z = 0 if corner.endswith("_left") else -HALF
    inner = corner.startswith("inner_")
    # 拐角的 1/8 方块：内角补齐台阶对面一侧，外角只保留该侧的台阶。
    quarter = {
        "origin": [-HALF if inner else 0, step_y, z],
        "size": [HALF, HALF, HALF],
        "uv": dict(step["uv"]),
    }
    # 参考 Java 模型省略与底板接触的一面；内角再省略紧贴主台阶的一面。
    shared_with_base = "up" if upside else "down"
    quarter["uv"].pop(shared_with_base)
    if inner:
        step["uv"].pop(shared_with_base)
        quarter["uv"].pop("west")  # RP 的 +X 面，即世界西面
    cubes[:] = [base, step, quarter] if inner else [base, quarter]
    return geo


def outputs() -> dict[Path, bytes]:
    generated = {}
    for path in sorted((paths.bp_dir() / "blocks").glob("g_*_stairs*.json")):
        original = path.read_bytes()
        document = patched_block(json.loads(original), path)
        if document is not None:
            generated[path] = encode_json(document, original)
    models = paths.rp_dir() / "models" / "blocks"
    for upside in (False, True):
        for corner in CORNERS:
            original = models / f"{model_id(corner, upside).removeprefix('geometry.')}.json"
            if corner == "none":
                geometry = read_json(original)
            else:
                geometry = corner_geometry(models, corner, upside)
                generated[original] = encode_json(geometry)
            ident = model_id(corner, upside, SANDSTONE_STRAIGHT)
            for model in geometry["minecraft:geometry"]:
                model["description"]["identifier"] = ident
                for bone in model["bones"]:
                    for cube in bone["cubes"]:
                        for face in ("up", "down"):
                            if face in cube["uv"]:
                                cube["uv"][face]["material_instance"] = face
            path = models / f"{ident.removeprefix('geometry.')}.json"
            generated[path] = encode_json(geometry)
    return generated


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="只检查产物，不写入文件")
    args = parser.parse_args()
    generated = outputs()
    changed = [path for path, data in generated.items() if not path.is_file() or path.read_bytes() != data]
    for path in changed:
        if args.check:
            print(f"不一致：{path.relative_to(paths.repo_root())}")
        else:
            path.write_bytes(generated[path])
    models = sum(path.parent.name == "blocks" and path.name.startswith("lit_") for path in generated)
    print(f"楼梯拐角：{len(generated) - models} 个 BP，{models} 个 RP，{len(changed)} 个文件{'不一致' if args.check else '更新'}")
    return int(args.check and bool(changed))


if __name__ == "__main__":
    raise SystemExit(main())
