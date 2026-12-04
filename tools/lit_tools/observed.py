# -*- coding: utf-8 -*-
"""observed —— 把一批 `.mcstructure` 的调色板固化成回归观测集

产物：`resources/data/source/mcstructure_observed.json`
     {files, names, combos: [[name, {state: value}, cells], ...]}

只存「方块名 + 状态 + 出现格数」，不存坐标与方块实体，可用于：
  * `coverage_v2` 算三档命中率（与 v1 基线 11889 组合同口径）
  * `mapgen_v2` 给 needsGhost 标真实触发量

用法：
    cd tools && python -m lit_tools observed --dir "C:/Users/<you>/Desktop"
    cd tools && python -m lit_tools observed --dir ./samples --out resources/data/source/mcstructure_observed.json
"""

from __future__ import annotations

import argparse
import json
import sys
from collections import Counter
from pathlib import Path

from . import paths

try:  # .mcstructure 最小解析库在工具链里的正式位置
    from . import mcstructure_min as mcstructure
except ImportError:  # 兼容 _mcstructure_probe 下的同名实现
    mcstructure = None


def load_parser():
    if mcstructure is not None:
        return mcstructure
    for extra in (paths.repo_root().parent / "_mcstructure_probe",):
        if (extra / "mcstructure_min.py").exists():
            sys.path.insert(0, str(extra))
            import mcstructure_min as parser  # type: ignore

            return parser
    raise FileNotFoundError("找不到 mcstructure_min.py（tools/lit_tools 或 _mcstructure_probe）")


def collect(root: Path) -> dict:
    parser = load_parser()
    files = sorted(root.rglob("*.mcstructure")) if root.is_dir() else [root]
    combos: Counter = Counter()
    names: set[str] = set()
    ok: list[str] = []
    skipped: list[str] = []
    for path in files:
        try:
            parsed = parser.load(str(path))
        except Exception as exc:  # 坏文件跳过，不中断
            skipped.append(f"{path.name}: {exc}")
            continue
        ok.append(path.name)
        palette = parsed["palette"]
        for layer in parsed["layers"]:
            for index in layer:
                if 0 <= index < len(palette):
                    entry = palette[index]
                    states = tuple(sorted((k, str(v)) for k, v in entry["states"].items()))
                    combos[(entry["name"], states)] += 1
                    names.add(entry["name"])
    return {
        "schema": 1,
        "note": "实测观测集：一批 .mcstructure 的调色板项与格数。用于 v2 映射表的覆盖回归与 needsGhost 推导，不含坐标。",
        "files": ok,
        "skipped": skipped,
        "names": sorted(names),
        "combos": [[name, dict(states), count] for (name, states), count in sorted(combos.items())],
    }


def write(root: Path, out: Path | None = None) -> Path:
    data = collect(root)
    dest = out or (paths.data_dir() / "source" / "mcstructure_observed.json")
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_text(json.dumps(data, ensure_ascii=False, indent=0) + "\n", encoding="utf-8")
    print(f"[ok] {dest}")
    print(f"     文件 {len(data['files'])}｜唯一名 {len(data['names'])}｜唯一组合 {len(data['combos'])}")
    for item in data["skipped"][:5]:
        print(f"[!] 跳过 {item}", file=sys.stderr)
    return dest


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="lit_tools observed", description="固化 .mcstructure 观测集")
    parser.add_argument("--dir", required=True, help="样本目录（递归）或单个 .mcstructure")
    parser.add_argument("--out", default=None, help="输出路径（默认 resources/data/source/mcstructure_observed.json）")
    args = parser.parse_args(argv)
    write(Path(args.dir), Path(args.out) if args.out else None)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
