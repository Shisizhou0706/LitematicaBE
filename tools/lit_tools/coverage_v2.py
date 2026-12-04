# -*- coding: utf-8 -*-
"""coverage_v2 —— 用实测观测集跑 v2 表的三档命中率（Exact / FamilyFallback / Generic）

数据源：resources/data/source/mcstructure_observed.json（33 个真实 .mcstructure 的调色板项）
统计口径：按「唯一 name+states 组合」计（与 v1 基线 11889 一致），另附按格数加权。

用法：
    cd tools && python -m lit_tools coverage_v2
    cd tools && python -m lit_tools coverage_v2 --json coverage_v2.json --top 40
"""

from __future__ import annotations

import json
import sys
from collections import Counter, defaultdict
from pathlib import Path

from . import paths
from .ghostmap_v2 import EXACT, FAMILY_FALLBACK, GENERIC, GhostMapV2, load_registry, load_table


def _run_once(engine: GhostMapV2, combos: list, top: int) -> dict:
    kinds = Counter()
    cells = Counter()
    by_family: dict[str, Counter] = defaultdict(Counter)
    generic_names: Counter = Counter()
    generic_cells: Counter = Counter()
    generic_sources: dict[str, str] = {}
    fallback = Counter()

    for name, states, count in combos:
        result = engine.resolve(name, states)
        kinds[result.kind] += 1
        cells[result.kind] += count
        fam = engine.family_of(name)
        fam_name = fam[0] if fam else "<none>"
        by_family[fam_name][result.kind] += 1
        if result.kind == GENERIC:
            target = result.wanted or name
            generic_names[target] += 1
            generic_cells[target] += count
            generic_sources.setdefault(target, name)
        elif result.kind == FAMILY_FALLBACK:
            fallback[f"{name} → {result.ghost}"] += 1

    total = sum(kinds.values()) or 1
    total_cells = sum(cells.values()) or 1
    return {
        "combos": total,
        "cells": sum(cells.values()),
        "byCombo": {
            "exact": kinds[EXACT], "familyFallback": kinds[FAMILY_FALLBACK], "generic": kinds[GENERIC],
            "exactPct": round(100.0 * kinds[EXACT] / total, 2),
            "exactPlusFamilyPct": round(100.0 * (kinds[EXACT] + kinds[FAMILY_FALLBACK]) / total, 2),
            "genericPct": round(100.0 * kinds[GENERIC] / total, 2),
        },
        "byCells": {
            "exact": cells[EXACT], "familyFallback": cells[FAMILY_FALLBACK], "generic": cells[GENERIC],
            "genericPct": round(100.0 * cells[GENERIC] / total_cells, 2),
        },
        "byFamily": {fam: dict(counter) for fam, counter in sorted(by_family.items())},
        "familyFallbackSamples": [sample for sample, _ in fallback.most_common(top)],
        "genericTop": [
            {"target": target, "source": generic_sources[target],
             "combos": combos_n, "cells": generic_cells[target]}
            for target, combos_n in generic_names.most_common(top)
        ],
    }


def run(top: int = 30, dest: Path | None = None) -> dict:
    data = paths.data_dir()
    table = load_table(data / "ghost_map_v2.json")
    registry = load_registry(paths.bp_dir())
    observed = json.loads((data / "source" / "mcstructure_observed.json").read_text(encoding="utf-8"))
    combos = observed.get("combos") or []

    engine = GhostMapV2(table, registry)
    report = _run_once(engine, combos, top)
    report["observedFiles"] = len(observed.get("files") or [])

    # 影子覆盖：假设 needsGhost 全部补齐（把缺口 ghost 当成已注册）后能到多少
    shadow_registry = dict(registry)
    for item in table.get("needsGhost") or []:
        shadow_registry.setdefault(item["ghost"], {"states": {k: {"kind": "unknown"} for k in item.get("states") or []},
                                                   "geometry": "", "file": "<needsGhost>"})
    shadow = GhostMapV2(table, shadow_registry)
    report["projected"] = _run_once(shadow, combos, top)

    if dest:
        dest.write_text(json.dumps(report, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    return report


def main(argv: list[str] | None = None) -> int:
    argv = list(sys.argv[1:] if argv is None else argv)
    top = 30
    dest = None
    i = 0
    while i < len(argv):
        if argv[i] == "--json" and i + 1 < len(argv):
            dest = Path(argv[i + 1])
            i += 2
        elif argv[i] == "--top" and i + 1 < len(argv):
            top = int(argv[i + 1])
            i += 2
        else:
            i += 1

    report = run(top=top, dest=dest)
    combo = report["byCombo"]
    cell = report["byCells"]
    print(f"观测文件 {report['observedFiles']}｜唯一组合 {report['combos']}｜格数 {report['cells']}")
    print(f"当前表：Exact {combo['exact']} ({combo['exactPct']}%)｜"
          f"FamilyFallback {combo['familyFallback']}｜Generic {combo['generic']} ({combo['genericPct']}%)"
          f"｜Exact+FF {combo['exactPlusFamilyPct']}%")
    print(f"按格数：Generic {cell['generic']} ({cell['genericPct']}%)")
    proj = report["projected"]["byCombo"]
    print(f"影子（needsGhost 补齐后）：Exact {proj['exactPct']}%｜Generic {proj['genericPct']}%"
          f"｜Exact+FF {proj['exactPlusFamilyPct']}%")
    print("Generic 前 15（目标 ghost / 源方块 / 组合 / 格数）：")
    for item in report["genericTop"][:15]:
        print(f"  {item['target']:<44} {item['source']:<40} {item['combos']:<5} {item['cells']}")
    if report["familyFallbackSamples"]:
        print("FamilyFallback 样例：")
        for line in report["familyFallbackSamples"][:10]:
            print(f"  {line}")
    if dest:
        print(f"[ok] {dest}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
