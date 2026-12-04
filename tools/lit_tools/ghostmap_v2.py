# -*- coding: utf-8 -*-
"""Ghost 映射表 v2 —— 参考实现（Python 侧，与 C++ `mapping/GhostMapV2` 语义一一对应）

用途
----
1. `mapgen_v2.py` 生成表后，用它做自检（每条规则都跑一遍 resolve）；
2. `coverage_v2.py` 用实测观测集算三档命中率（Exact / FamilyFallback / Generic）；
3. 施工期作为 C++ 实现的**可执行规格**：C++ 那边照这份逻辑写，行为对不上就是 bug。

解析顺序（写死）
---------------
    0. 规范化        名小写；状态键去 `minecraft:` 前缀后比较；bool 值按 valueAliases 归一
    1. nameOverrides 状态值把整块换成另一个方块（如 *_double_slab），clearStates 丢弃全部状态
    2. blocks        精确名条目（含 when 变体列表）
    3. families      族骨架：match 最长优先 → 材质提取 → 变体 when → ghost 模板
                     —— 必须在 direct 之前：楼梯/门这类必须带状态，直推会丢朝向
    4. direct        名字直推 `lit:g_<名>`（+ 有限别名后缀 _top/_front/_side）
    5. default       兜底 lit:g_generic

三档
----
    Exact          第 1/2/4 层命中，或族变体名与源名严格一一对应
    FamilyFallback 第 3 层命中（靠族骨架推出来的）
    Generic        没命中，或命中的目标 ghost 在 BP 里没注册

**诚实失败**：族命中但目标 ghost 未注册 → 直接 Generic，不拿别族/别材质的 ghost 顶替。
`wanted` 字段记下本应命中的 ghost，供出工单。

本模块只读「表 + BP 注册表」，不写任何资源包。
"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Mapping, Sequence

EXACT = "Exact"
FAMILY_FALLBACK = "FamilyFallback"
GENERIC = "Generic"

_BOOL_TRUE = {"1", "true"}
_BOOL_FALSE = {"0", "false"}


# ───────────────────────── 工具 ─────────────────────────
def bare(name: str) -> str:
    """去掉命名空间前缀（比较与模板展开用短名）。"""
    return name.split(":", 1)[1] if ":" in name else name


def match_pattern(pattern: str, text: str) -> bool:
    """名字模式：`*x` 后缀 / `x*` 前缀 / `*x*` 包含 / `x` 精确 / `*` 全部。"""
    if pattern == "*":
        return True
    if pattern.startswith("*") and pattern.endswith("*"):
        return pattern[1:-1] in text
    if pattern.startswith("*"):
        return text.endswith(pattern[1:])
    if pattern.endswith("*"):
        return text.startswith(pattern[:-1])
    return text == pattern


def norm_bool(value: object) -> str:
    """bool 归一：0/false → 0，1/true → 1；其它转小写原样返回。"""
    low = str(value).strip().lower()
    if low in _BOOL_TRUE:
        return "1"
    if low in _BOOL_FALSE:
        return "0"
    return low


# ───────────────────────── BP 注册表 ─────────────────────────
def parse_state_decl(decl: object) -> dict:
    """解析 BP 方块 json 里的单个状态声明 → {'kind': 'enum'|'range', 'values'|min/max}。"""
    if isinstance(decl, list):
        decl = {"values": decl}
    if isinstance(decl, dict):
        values = decl.get("values", decl)
        if isinstance(values, list):
            return {"kind": "enum", "values": [str(v).lower() for v in values],
                    "boolean": bool(values) and all(isinstance(v, bool) for v in values)}
        if isinstance(values, dict) and "min" in values and "max" in values:
            return {"kind": "range", "min": int(values["min"]), "max": int(values["max"])}
    return {"kind": "unknown", "values": []}


def load_registry(bp_dir: Path) -> dict[str, dict]:
    """扫描 BP 的 blocks/*.json → {identifier: {'states','geometry','file'}}。"""
    registry: dict[str, dict] = {}
    for path in sorted(Path(bp_dir).glob("blocks/*.json")):
        try:
            doc = json.loads(path.read_text(encoding="utf-8"))
        except json.JSONDecodeError:
            continue
        block = doc.get("minecraft:block") or {}
        desc = block.get("description") or {}
        ident = desc.get("identifier")
        if not ident:
            continue
        states = {key: parse_state_decl(decl) for key, decl in (desc.get("states") or {}).items()}
        components = block.get("components") or {}
        geometry = components.get("minecraft:geometry")
        if isinstance(geometry, dict):
            geometry = geometry.get("identifier")
        registry[ident] = {
            "file": path.name,
            "states": states,
            "geometry": geometry or "",
        }
    return registry


# ───────────────────────── 结果 ─────────────────────────
@dataclass
class Match:
    ghost: str
    kind: str
    rule: str
    states: dict[str, str] = field(default_factory=dict)
    dropped: list[str] = field(default_factory=list)
    wanted: str = ""

    def text(self) -> str:
        if not self.states:
            return self.ghost
        inner = ",".join(f"{k}={v}" for k, v in sorted(self.states.items()))
        return f"{self.ghost}[{inner}]"


# ───────────────────────── 表 ─────────────────────────
class GhostMapV2:
    def __init__(self, table: dict, registry: Mapping[str, dict]):
        self.table = table
        self.registry = dict(registry)
        self.registered = set(self.registry)
        self.default = table.get("default", "lit:g_generic")
        self.direct = table.get("direct") or {}
        self.blocks = table.get("blocks") or {}
        self.globals = table.get("global") or {}
        self.overrides = table.get("nameOverrides") or []
        self.exclude = {bare(x).lower() for x in (self.direct.get("exclude") or [])}

        fams = []
        for name, fam in (table.get("families") or {}).items():
            longest = max((len(m) for m in fam.get("match") or []), default=0)
            fams.append((longest, name, fam))
        fams.sort(key=lambda item: (-item[0], item[1]))
        self.family_order = [(name, fam) for _, name, fam in fams]

        # 全局最长匹配索引：同一个名可能同时匹配 `*_sign` 和 `*_hanging_sign`
        pairs = []
        for name, fam in (table.get("families") or {}).items():
            for pattern in fam.get("match") or []:
                pairs.append((len(pattern), name, fam, pattern))
        pairs.sort(key=lambda item: (-item[0], item[1]))
        self.match_index = pairs

        self._cache: dict[tuple, Match] = {}
        self.counters = {EXACT: 0, FAMILY_FALLBACK: 0, GENERIC: 0}
        self.generic_top: dict[str, int] = {}

    # ── 匹配原语 ──
    @staticmethod
    def _match(pattern: str, text: str) -> bool:
        return match_pattern(pattern, text)

    def family_of(self, name: str) -> tuple[str, dict] | None:
        """全局最长 match 优先（`*_hanging_sign` 胜过 `*_sign`）。"""
        short = bare(name).lower()
        for _length, fam_name, fam, pattern in self.match_index:
            if match_pattern(pattern, short):
                return fam_name, fam
        return None

    @staticmethod
    def material_of(name: str, fam: dict) -> tuple[str, bool]:
        """提取材质名 → (material, aliased)。aliased=True 表示经过别名归一（→ FamilyFallback）。"""
        short = bare(name).lower()
        spec = fam.get("material") or {}
        for strip in spec.get("strip") or []:
            if strip and short.endswith(strip):
                short = short[: -len(strip)]
                break
        aliased = False
        exact = spec.get("aliasExact") or {}
        if short in exact:
            short = exact[short]
            aliased = True
        for old, new in (spec.get("alias") or {}).items():
            if old in short:
                short = short.replace(old, new)
                aliased = True
        return short, aliased

    # ── 条件 ──
    @staticmethod
    def _cond_hit(cond: Mapping[str, object], src: Mapping[str, str]) -> bool:
        for key, want in cond.items():
            got = src.get(bare(str(key)).lower())
            if want == "*":
                if got is None:
                    return False
                continue
            if got is None:
                return False
            if norm_bool(got) != norm_bool(want) and str(got) != str(want):
                return False
        return True

    # ── 状态映射 ──
    def _map_states(self, spec: Mapping[str, dict], src: Mapping[str, str]) -> tuple[dict[str, str], set[str]]:
        out: dict[str, str] = {}
        used: set[str] = set()
        for ghost_key, rule in spec.items():
            if "value" in rule:
                out[ghost_key] = str(rule["value"]).lower()
                continue
            source = bare(str(rule.get("from", ""))).lower()
            if source not in src:
                continue
            raw = src[source]
            rtype = rule.get("type")
            value = norm_bool(raw) if rtype == "bool" else str(raw)
            if rtype == "bool" and value not in ("0", "1"):
                continue
            mapping = rule.get("map")
            if isinstance(mapping, dict):
                table = {norm_bool(k) if rtype == "bool" else str(k): str(v) for k, v in mapping.items()}
                if value in table:
                    out[ghost_key] = table[value]
                    used.add(source)
                continue
            out[ghost_key] = value
            used.add(source)
        return out, used

    def _apply_global(self, src: Mapping[str, str], consumed: set[str]) -> tuple[dict[str, str], list[str]]:
        out: dict[str, str] = {}
        done = set(consumed)
        for key, rule in self.globals.items():
            source = bare(str(key)).lower()
            if source not in src or source in done:
                continue
            done.add(source)
            if rule.get("drop"):
                continue
            target = bare(str(rule.get("to", source))).lower()
            value = src[source]
            if rule.get("type") == "bool":
                value = norm_bool(value)
            mapping = rule.get("map")
            if isinstance(mapping, dict):
                str_map = {str(k): str(v) for k, v in mapping.items()}
                if value in str_map:
                    value = str_map[value]
            out[target] = value
        dropped = [k for k in src if k not in done]
        return out, dropped

    # ── 主流程 ──
    def resolve(self, name: str, states: Mapping[str, object] | None = None) -> Match:
        states = states or {}
        key = (name.lower(), tuple(sorted((bare(k).lower(), str(v)) for k, v in states.items())))
        cached = self._cache.get(key)
        if cached is not None:
            return cached
        result = self._resolve_uncached(name, states)
        self._cache[key] = result
        self.counters[result.kind] += 1
        if result.kind == GENERIC:
            tag = result.wanted or name
            self.generic_top[tag] = self.generic_top.get(tag, 0) + 1
        return result

    def _finish(self, ghost: str, kind: str, rule: str, ghost_states: dict[str, str],
                dropped: list[str], wanted: str = "") -> Match:
        if ghost not in self.registered:
            return Match(self.default, GENERIC, rule, {}, dropped, wanted or ghost)
        declared = self.registry[ghost]["states"]
        valid = {}
        for key, value in ghost_states.items():
            spec = declared.get(key)
            if spec is None:
                continue
            if spec["kind"] == "enum":
                if spec.get("boolean"):
                    value = {"0": "false", "1": "true"}.get(norm_bool(value), value)
                if value not in spec["values"]:
                    continue
            elif spec["kind"] == "range":
                if not value.removeprefix("-").isascii() or not value.removeprefix("-").isdecimal():
                    continue
                if not spec["min"] <= int(value) <= spec["max"]:
                    continue
            valid[key] = value
        return Match(ghost, kind, rule, valid, dropped, "")

    def _resolve_uncached(self, name: str, states: Mapping[str, object]) -> Match:
        src = {bare(k).lower(): str(v) for k, v in states.items()}
        short = bare(name).lower()

        # 1. nameOverrides
        for idx, rule in enumerate(self.overrides):
            if not any(self._match(p, short) for p in rule.get("match") or []):
                continue
            if not self._cond_hit(rule.get("when") or {}, src):
                continue
            material, _aliased = self.material_of(name, {"material": rule.get("material") or {}})
            ghost = str(rule.get("ghost", "")).replace("{material}", material)
            if rule.get("clearStates"):
                return self._finish(ghost, EXACT, f"overrides#{idx}", {}, list(src))
            out, used = self._map_states(rule.get("ghostStates") or {}, src)
            g_out, dropped = self._apply_global(src, used)
            out.update({k: v for k, v in g_out.items() if k not in out})
            return self._finish(ghost, EXACT, f"overrides#{idx}", out, dropped)

        # 2. blocks（精确名）
        entry = self.blocks.get("minecraft:" + short) or self.blocks.get(short)
        if isinstance(entry, dict):
            ghost = ""
            for variant in entry.get("when") or []:
                if self._cond_hit(variant.get("if") or {}, src):
                    ghost = str(variant.get("ghost", ""))
                    break
            if not ghost:
                ghost = str(entry.get("ghost", ""))
            if ghost:
                out, used = self._map_states(entry.get("ghostStates") or {}, src)
                used |= {bare(d).lower() for d in entry.get("drop") or []}
                g_out, dropped = self._apply_global(src, used)
                out.update({k: v for k, v in g_out.items() if k not in out})
                return self._finish(ghost, EXACT, f"blocks:{short}", out, dropped)

        # 3. families
        hit = self.family_of(name)
        if hit:
            fam_name, fam = hit
            material, aliased = self.material_of(name, fam)
            chosen = None
            for variant in fam.get("variants") or []:
                need = variant.get("whenMaterial")
                if need == "any" and not material:
                    continue
                if need == "none" and material:
                    continue
                if not self._cond_hit(variant.get("when") or {}, src):
                    continue
                chosen = variant
                break
            if chosen is not None:
                template = str(chosen.get("ghost", ""))
                ghost = (template.replace("{material}", material) if material
                         else str(chosen.get("ghostNoMaterial") or template.replace("_{material}", "")))
                only = chosen.get("onlyStates")
                spec = {
                    key: rule for key, rule in (fam.get("ghostStates") or {}).items()
                    if not only or key in only
                }
                out, used = self._map_states(spec, src)
                used |= {bare(d).lower() for d in fam.get("drop") or []}
                g_out, dropped = self._apply_global(src, used)
                out.update({k: v for k, v in g_out.items() if k not in out})
                # 材质名与源名严格一致 → Exact；经过别名归一 → FamilyFallback
                kind = FAMILY_FALLBACK if (aliased or fam.get("familyOnly")) else EXACT
                return self._finish(ghost, kind, f"families:{fam_name}", out, dropped, ghost)

        # 4. direct
        if short not in self.exclude:
            template = self.direct.get("template", "lit:g_{bare}")
            for suffix in self.direct.get("aliasSuffixes") or [""]:
                ghost = template.replace("{bare}", short + suffix)
                if ghost in self.registered:
                    g_out, dropped = self._apply_global(src, set())
                    label = "direct" if not suffix else f"direct{suffix}"
                    return self._finish(ghost, EXACT, label, g_out, dropped, ghost)
        # 5. default
        wanted = ""
        if short not in self.exclude:
            wanted = self.direct.get("template", "lit:g_{bare}").replace("{bare}", short)
        elif hit:
            wanted = f"lit:g_{self.material_of(name, hit[1])[0]}"
        return Match(self.default, GENERIC, "default", {}, list(src), wanted)

    # ── 统计 ──
    def stats(self) -> dict:
        total = sum(self.counters.values()) or 1
        return {
            "total": sum(self.counters.values()),
            "exact": self.counters[EXACT],
            "familyFallback": self.counters[FAMILY_FALLBACK],
            "generic": self.counters[GENERIC],
            "exactPct": 100.0 * self.counters[EXACT] / total,
            "exactPlusFamilyPct": 100.0 * (self.counters[EXACT] + self.counters[FAMILY_FALLBACK]) / total,
            "genericPct": 100.0 * self.counters[GENERIC] / total,
            "cacheSize": len(self._cache),
            "genericTop": sorted(self.generic_top.items(), key=lambda kv: -kv[1])[:20],
        }

    # ── 加载期静态校验 ──
    def validate(self) -> dict:
        """区分两类问题：
        * `missingDirectGhosts` —— blocks / nameOverrides 里写死的 ghost 不存在：表错，要修表；
        * `missingFamilyTemplates` —— 族里的无材质兜底模板不存在：BP 缺口，走 needsGhost。
        """
        direct_missing: dict[str, int] = {}
        family_missing: dict[str, int] = {}
        bad_states: list[str] = []

        def note(bucket: dict, ghost: str) -> None:
            if ghost and "{" not in ghost and ghost not in self.registered:
                bucket[ghost] = bucket.get(ghost, 0) + 1

        def check_keys(label: str, ghost: str, keys: Sequence[str]) -> None:
            if ghost in self.registry:
                declared = self.registry[ghost]["states"]
                for key in keys:
                    if key not in declared:
                        bad_states.append(f"{label}: {ghost} 未声明 {key}")

        for rule in self.overrides:
            ghost = str(rule.get("ghost", ""))
            note(direct_missing, ghost)
            if not rule.get("clearStates"):
                check_keys("nameOverrides", ghost, list(rule.get("ghostStates") or {}))
        for name, entry in self.blocks.items():
            for target in [entry, *(entry.get("when") or [])]:
                ghost = str(target.get("ghost", ""))
                note(direct_missing, ghost)
                check_keys(name, ghost, list(entry.get("ghostStates") or {}))
        for fam_name, fam in self.family_order:
            keys = list((fam.get("ghostStates") or {}).keys())
            for variant in fam.get("variants") or []:
                template = str(variant.get("ghost", ""))
                if "{" in template:
                    continue
                note(family_missing, template)
                only = variant.get("onlyStates")
                check_keys(fam_name, template, [key for key in keys if not only or key in only])
        return {
            "families": len(self.family_order),
            "blocks": len(self.blocks),
            "globals": len(self.globals),
            "overrides": len(self.overrides),
            "missingDirectGhosts": direct_missing,
            "missingFamilyTemplates": family_missing,
            "badStates": bad_states,
        }


def load_table(path: Path) -> dict:
    return json.loads(Path(path).read_text(encoding="utf-8"))
