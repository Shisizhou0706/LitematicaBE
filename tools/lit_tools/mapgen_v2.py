# -*- coding: utf-8 -*-
"""mapgen_v2 —— 生成 `resources/data/ghost_map_v2.json`（Ghost 映射表 v2）

本表接收基岩方块名和状态，包括从 `.litematic` 转换后的方块。

设计原则（本次修订的口径）
--------------------------
1. **诚实指定映射**：只写「目标 ghost 是哪个」和「源状态键怎么落到 ghost 状态键」。
   跨族冒充（`*_wall → lit:g_stone_bricks`、`stone_button → lit:g_stone`）一律禁止。
2. **缺的 ghost 不顶替**：族命中但目标 ghost 没注册 → 解析落 `lit:g_generic`，
   同时把这条缺口写进表内 `needsGhost` 和 `resources/data/ghost_map_v2.missing.json`。
   补 BP json 后**不用改表**，自动从 Generic 升到 Exact。
3. **缺的状态能力不硬塞**：目标 ghost 没声明的状态键一律不写（族谱里写到 `ghostStates`
   只是「契约」：补 ghost 时按这个键实现）。目标 ghost 没有的能力记进 `needsFeature`。

输入
----
    resources/data/source/bedrock_states.json               基岩方块状态键
    resources/data/source/block_names.json                 补充方块名与别名
    resources/data/source/mcstructure_observed.json         33 个实测样本（名字/组合）
    resources/addon/LitematicaBE_BP/blocks/*.json           ghost 注册表（唯一存在性权威）

输出
----
    resources/data/ghost_map_v2.json          表本体
    resources/data/ghost_map_v2.missing.json  缺口清单（needsGhost / needsFeature）
"""

from __future__ import annotations

import json
import sys
from collections import Counter, OrderedDict, defaultdict
from dataclasses import dataclass, field
from pathlib import Path

from . import paths
from .ghostmap_v2 import GhostMapV2, bare, load_registry, match_pattern

SCHEMA = 2
TARGET = "mcstructure"
BEDROCK_VERSION = "1.26.60"
BLOCK_VERSION = 18168865

# ══════════════════════════════════════════════════════════════════════
# 族谱 —— 本文件里唯一的人写知识
#
# 每族字段：
#   match            名字模式（"*_xxx" 后缀 / "xxx*" 前缀 / "xxx" 精确 / "*a*" 包含）
#   material         材质提取：strip 列表（按序尝试）、alias（材质名归一）
#   variants         ghost 候选，按「when 条件数」降序取第一个满足的；
#                    whenMaterial: "any" 需要材质非空，"none" 需要材质为空
#   ghostStates      源键 → ghost 键的逐键规则（ghost 侧没声明的键不会写）
#   drop             本族额外丢弃的源键
#   attrs            ghost 语义属性（solid / occludes）
#   evidence         依据：structgen 族、v1 实测、BP 现状
# ══════════════════════════════════════════════════════════════════════
FAMILIES: "OrderedDict[str, dict]" = OrderedDict()


def _fam(name: str, **kw) -> None:
    FAMILIES[name] = kw


# ── 楼梯：BP 有 lit:dir(0..3) + lit:corner(5 值)，上半用独立 ghost ──
_fam(
    "stairs",
    match=["*_stairs"],
    material={"strip": ["_stairs"], "aliasExact": {
        "stone": "cobblestone", "normal_stone": "stone", "prismarine_brick": "prismarine_bricks",
        "end_stone_brick": "end_brick",
    }},
    variants=[
        {"when": {"upside_down_bit": "1"}, "ghost": "lit:g_{material}_stairs_up"},
        {"ghost": "lit:g_{material}_stairs"},
    ],
    ghostStates={
        "lit:dir": {"from": "weirdo_direction", "type": "int"},
        "lit:corner": {"from": "minecraft:corner", "type": "string"},
    },
    attrs={"solid": True, "occludes": False, "shape": "stairs"},
    evidence="structgen:state_families.stairs；v1:oak_stairs 同键同值；BP:lit:g_*_stairs[lit:dir,lit:corner]",
)

# ── 台阶：BP 用 _slab / _slab_top / _slab_double 三个 ghost，无状态 ──
_fam(
    "slab",
    match=["*_slab"],
    material={"strip": ["_slab"]},
    variants=[
        {"when": {"minecraft:vertical_half": "top"}, "ghost": "lit:g_{material}_slab_top"},
        {"ghost": "lit:g_{material}_slab"},
    ],
    ghostStates={},
    drop=["minecraft:vertical_half", "vertical_half"],
    attrs={"solid": True, "occludes": False, "shape": "slab"},
    evidence="world: oak_slab 只出 minecraft:vertical_half；BP:lit:g_*_slab/_slab_top 皆无状态",
)

# ── 墙：四向高低连接与中央立柱 ──
_fam(
    "wall",
    match=["*_wall"],
    material={"strip": ["_wall"]},
    variants=[{"ghost": "lit:g_{material}_wall"}],
    ghostStates={
        "lit:e": {"from": "wall_connection_type_east", "type": "string",
                  "map": {"none": 0, "short": 1, "tall": 2}},
        "lit:n": {"from": "wall_connection_type_north", "type": "string",
                  "map": {"none": 0, "short": 1, "tall": 2}},
        "lit:s": {"from": "wall_connection_type_south", "type": "string",
                  "map": {"none": 0, "short": 1, "tall": 2}},
        "lit:w": {"from": "wall_connection_type_west", "type": "string",
                  "map": {"none": 0, "short": 1, "tall": 2}},
        "lit:post": {"from": "wall_post_bit", "type": "bool"},
    },
    attrs={"solid": True, "occludes": False, "shape": "wall"},
    evidence="structgen:state_families.wall；BP 骨骼显隐控制四向高低连接与立柱",
)

# ── 栅栏 / 铁栏杆 / 玻璃板：连接键是 minecraft:connection_*（0/1） ──
_CONN = {
    "lit:e": {"from": "minecraft:connection_east", "type": "bool"},
    "lit:n": {"from": "minecraft:connection_north", "type": "bool"},
    "lit:s": {"from": "minecraft:connection_south", "type": "bool"},
    "lit:w": {"from": "minecraft:connection_west", "type": "bool"},
}

_fam(
    "fence",
    match=["*_fence"],
    material={"strip": ["_fence"]},
    variants=[{"ghost": "lit:g_{material}_fence"}],
    ghostStates=dict(_CONN),
    attrs={"solid": True, "occludes": False, "shape": "fence"},
    evidence="world: oak_fence 四向 minecraft:connection_*",
)

_fam(
    "bars",
    match=["*_bars"],
    material={"strip": ["_bars"]},
    variants=[{"ghost": "lit:g_{material}_bars"}],
    ghostStates=dict(_CONN),
    attrs={"solid": True, "occludes": False, "shape": "bars"},
    evidence="world: 栏杆四向 connection",
)

_fam(
    "pane",
    match=["*_pane"],
    material={"strip": ["_pane"]},
    variants=[{"ghost": "lit:g_{material}_pane"}],
    ghostStates=dict(_CONN),
    attrs={"solid": True, "occludes": False, "shape": "pane"},
    evidence="world: *_stained_glass_pane 四向 connection",
)

# ── 门：四个 ghost 覆盖 upper × open，lit:dir 由 cardinal_direction 决定 ──
_fam(
    "door",
    match=["*_door"],
    # Bedrock 1.26 的 oak_door 与旧名 wooden_door 是同一个方块（同一材质）
    material={"strip": ["_door"], "aliasExact": {"oak": "wooden"}},
    variants=[
        {"when": {"upper_block_bit": "1", "open_bit": "1"},
         "ghost": "lit:g_{material}_door_open_upper",
         "onlyStates": ["lit:dir", "lit:hinge"]},
        {"when": {"upper_block_bit": "1"}, "ghost": "lit:g_{material}_door_upper",
         "onlyStates": ["lit:dir"]},
        {"when": {"open_bit": "1"}, "ghost": "lit:g_{material}_door_open",
         "onlyStates": ["lit:dir", "lit:hinge"]},
        {"ghost": "lit:g_{material}_door", "onlyStates": ["lit:dir"]},
    ],
    ghostStates={
        "lit:dir": {"from": "minecraft:cardinal_direction", "type": "string",
                    "map": {"south": 0, "west": 1, "north": 2, "east": 3}},
        "lit:hinge": {"from": "door_hinge_bit", "type": "bool"},
    },
    attrs={"solid": True, "occludes": False, "shape": "door"},
    evidence="v1:oak_door 实测 lit:dir 映射 south/west/north/east→0..3 + lit:hinge←door_hinge_bit",
)

# ── 活板门：BP 只有 _trapdoor/_open/_top，缺 _open_top ──
_fam(
    "trapdoor",
    match=["*_trapdoor", "trapdoor"],
    # Bedrock 的 oak_trapdoor 在 BP 里就是无材质的 lit:g_trapdoor
    material={"strip": ["_trapdoor", "trapdoor"], "aliasExact": {"oak": ""}},
    variants=[
        {"when": {"open_bit": "1", "upside_down_bit": "1"},
         "ghost": "lit:g_{material}_trapdoor_open_top", "ghostNoMaterial": "lit:g_trapdoor_open_top"},
        {"when": {"open_bit": "1"},
         "ghost": "lit:g_{material}_trapdoor_open", "ghostNoMaterial": "lit:g_trapdoor_open"},
        {"when": {"upside_down_bit": "1"},
         "ghost": "lit:g_{material}_trapdoor_top", "ghostNoMaterial": "lit:g_trapdoor_top"},
        {"ghost": "lit:g_{material}_trapdoor", "ghostNoMaterial": "lit:g_trapdoor"},
    ],
    ghostStates={"lit:dir": {"from": "direction", "type": "int"}},
    attrs={"solid": True, "occludes": False, "shape": "trapdoor"},
    evidence="world: trapdoor 出 direction/open_bit/upside_down_bit；v1:oak_trapdoor 用 _top/_open 两变体，缺 open+top 组合",
)

# ── 栅栏门：ghost 声明 lit:dir + lit:open ──
_fam(
    "fence_gate",
    match=["*_fence_gate", "fence_gate"],
    material={"strip": ["_fence_gate", "fence_gate"]},
    variants=[
        {"whenMaterial": "none", "ghost": "lit:g_oak_fence_gate"},
        {"ghost": "lit:g_{material}_fence_gate"},
    ],
    ghostStates={
        "lit:dir": {"from": "minecraft:cardinal_direction", "type": "string",
                    "map": {"south": 0, "west": 1, "north": 2, "east": 3}},
        "lit:open": {"from": "open_bit", "type": "bool"},
    },
    drop=["in_wall_bit"],
    attrs={"solid": True, "occludes": False, "shape": "fence_gate"},
    evidence="BP:lit:g_*_fence_gate[lit:dir(0..3),lit:open(bool)]；嵌墙外观待补",
)

# ── 箱子：lit:dir 直接吃 cardinal_direction 字符串 ──
_fam(
    "chest",
    match=["*_chest", "chest"],
    material={"strip": ["_chest", "chest"]},
    variants=[
        {"whenMaterial": "none", "ghost": "lit:g_chest"},
        {"ghost": "lit:g_{material}_chest"},
    ],
    ghostStates={
        "lit:dir": {"from": "minecraft:cardinal_direction", "type": "string",
                    "map": {"north": "north", "east": "east", "south": "south", "west": "west"}},
    },
    attrs={"solid": True, "occludes": True, "shape": "chest",
           "container": {"kind": "chest", "slots": 27}, "entityKeys": ["Items"]},
    evidence="world:chest 只出 minecraft:cardinal_direction；BP:lit:g_chest 声明 lit:dir 枚举 north/east/south/west",
)

# ── 床：床头、床尾分格渲染 ──
_fam(
    "bed",
    match=["*_bed", "bed"],
    material={"strip": ["_bed", "bed"]},
    variants=[
        {"whenMaterial": "none", "ghost": "lit:g_bed"},
        {"ghost": "lit:g_{material}_bed"},
    ],
    ghostStates={
        "lit:dir": {"from": "direction", "type": "int"},
        "lit:head": {"from": "head_piece_bit", "type": "bool"},
    },
    attrs={"solid": True, "occludes": False, "shape": "bed"},
    evidence="world:bed 出 direction/head_piece_bit/occupied_bit；BP 分别绘制床头和床尾",
)

# ── 农作物：growth 0..7 逐值对应 stage 模型（BP 只有 1/3/7 若干） ──
_fam(
    "crop",
    match=["wheat", "carrots", "potatoes", "beetroots", "nether_wart",
           "torchflower_crop", "pitcher_crop", "sweet_berry_bush"],
    material={"strip": []},
    variants=[
        {"when": {"growth": str(age)}, "ghost": f"lit:g_{{material}}_stage{age}"}
        for age in range(8)
    ] + [{"ghost": "lit:g_{material}"}],
    ghostStates={},
    drop=["growth", "upper_block_bit"],
    attrs={"solid": False, "occludes": False, "shape": "crop"},
    evidence="v1:wheat→g_wheat_stage7、carrots→g_carrots_stage3；BP 只有 stage1/3/7 若干，其余进 needsGhost",
)

# ── 高草/双格植物：BP 只有 _top ──
_fam(
    "double_plant",
    match=["sunflower", "lilac", "rose_bush", "peony", "large_fern", "tall_grass"],
    material={"strip": []},
    variants=[
        {"when": {"upper_block_bit": "1"}, "ghost": "lit:g_{material}_top"},
        {"ghost": "lit:g_{material}"},
    ],
    ghostStates={},
    drop=["upper_block_bit"],
    attrs={"solid": False, "occludes": False, "shape": "cross"},
    evidence="v1:rose_bush→g_rose_bush_top；BP 只有 *_top，下半缺",
)

# ── 告示牌：站立 / 墙挂 / 悬挂 / 墙挂悬挂，四种形状 ──
_fam(
    "sign_hanging",
    match=["*_hanging_sign", "hanging_sign"],
    material={"strip": ["_hanging_sign", "hanging_sign"], "aliasExact": {"": "oak", "darkoak": "dark_oak"}},
    variants=[{"ghost": "lit:g_{material}_hanging_sign"}],
    ghostStates={
        "lit:dir": {"from": "ground_sign_direction", "type": "int"},
        "lit:facing": {"from": "facing_direction", "type": "int"},
        "lit:attached": {"from": "attached_bit", "type": "bool"},
        "lit:hanging": {"from": "hanging", "type": "bool"},
    },
    attrs={"solid": False, "occludes": False, "shape": "sign"},
    evidence="world: *_hanging_sign 出 ground_sign_direction + attached_bit/hanging",
)

_fam(
    "sign_wall",
    match=["*_wall_sign", "wall_sign"],
    material={"strip": ["_wall_sign", "wall_sign"], "aliasExact": {"dark_oak": "darkoak", "oak": ""}},
    variants=[
        {"whenMaterial": "none", "ghost": "lit:g_wall_sign"},
        {"ghost": "lit:g_{material}_wall_sign"},
    ],
    ghostStates={
        "lit:dir": {"from": "facing_direction", "type": "int"},
    },
    attrs={"solid": False, "occludes": False, "shape": "sign"},
    evidence="world: *_wall_sign 出 facing_direction",
)

_fam(
    "sign_standing",
    match=["*_standing_sign", "standing_sign", "oak_sign", "*_sign"],
    material={"strip": ["_standing_sign", "standing_sign", "_sign"],
              "aliasExact": {"dark_oak": "darkoak", "oak": ""}},
    variants=[
        {"whenMaterial": "none", "ghost": "lit:g_standing_sign"},
        {"ghost": "lit:g_{material}_standing_sign"},
    ],
    ghostStates={
        "lit:dir": {"from": "ground_sign_direction", "type": "int"},
    },
    attrs={"solid": False, "occludes": False, "shape": "sign"},
    evidence="world: standing_sign 出 ground_sign_direction",
)

# ── 物品展示架：朝向与充能外观 ──
_fam(
    "shelf",
    match=["*_shelf", "shelf"],
    material={"strip": ["_shelf", "shelf"], "excludeMatch": ["bookshelf", "chiseled_bookshelf"]},
    variants=[
        {"whenMaterial": "none", "ghost": "lit:g_shelf"},
        {"ghost": "lit:g_{material}_shelf"},
    ],
    ghostStates={
        "lit:dir": {"from": "minecraft:cardinal_direction", "type": "string",
                    "map": {"north": "north", "east": "east", "south": "south", "west": "west"}},
        "lit:powered": {"from": "powered_bit", "type": "bool"},
        "lit:type": {"from": "powered_shelf_type", "type": "int"},
    },
    attrs={"solid": True, "occludes": False, "shape": "shelf"},
    evidence="world:*_shelf 出 minecraft:cardinal_direction/powered_bit/powered_shelf_type",
)

# ── 按钮 / 压力板 / 旗帜 / 头颅 ──
_fam(
    "button",
    match=["*_button", "button"],
    material={"strip": ["_button", "button"], "aliasExact": {"oak": "wooden"}},
    variants=[
        {"whenMaterial": "none", "ghost": "lit:g_button"},
        {"ghost": "lit:g_{material}_button"},
    ],
    ghostStates={
        "lit:facing": {"from": "facing_direction", "type": "int"},
        "lit:pressed": {"from": "button_pressed_bit", "type": "bool"},
    },
    attrs={"solid": False, "occludes": False, "shape": "button"},
    evidence="world: 按钮朝向与按下状态",
)

_fam(
    "pressure_plate",
    match=["*_pressure_plate"],
    material={"strip": ["_pressure_plate"], "aliasExact": {"oak": "wooden"}},
    variants=[{"ghost": "lit:g_{material}_pressure_plate"}],
    ghostStates={"lit:pressed": {"from": "redstone_signal", "type": "int"}},
    attrs={"solid": False, "occludes": False, "shape": "pressure_plate"},
    evidence="world: 压力板 redstone_signal；BP 共用抬起与压下两种高度",
)

_fam(
    "banner",
    match=["standing_banner", "wall_banner"],
    material={"strip": []},
    variants=[
        {"when": {"facing_direction": "*"}, "ghost": "lit:g_wall_banner"},
        {"ghost": "lit:g_standing_banner"},
    ],
    ghostStates={"lit:dir": {"from": "ground_sign_direction", "type": "int"}},
    attrs={"solid": False, "occludes": False, "shape": "banner"},
    evidence="world:standing_banner 出 ground_sign_direction，wall_banner 出 facing_direction；BP 零 ghost",
)

_fam(
    "head",
    match=["*_head", "*_skull", "head", "skull"],
    material={"strip": ["_head", "_skull", "head", "skull"]},
    variants=[
        {"whenMaterial": "none", "ghost": "lit:g_head"},
        {"ghost": "lit:g_{material}_head"},
    ],
    ghostStates={"lit:dir": {"from": "facing_direction", "type": "int"}},
    attrs={"solid": False, "occludes": False, "shape": "head"},
    evidence="world:zombie_head/player_head 出 facing_direction；BP 零 ghost",
)

# ── 铜傀儡雕像 ──
_fam(
    "statue",
    match=["*_golem_statue"],
    material={"strip": ["_golem_statue"]},
    variants=[{"ghost": "lit:g_{material}_golem_statue"}],
    ghostStates={
        "lit:dir": {"from": "minecraft:cardinal_direction", "type": "string",
                    "map": {"north": "north", "east": "east", "south": "south", "west": "west"}},
    },
    attrs={"solid": True, "occludes": False, "shape": "statue"},
    evidence="world:*_copper_golem_statue 出 minecraft:cardinal_direction",
)

# ── 避雷针 ──
_fam(
    "lightning_rod",
    match=["*_lightning_rod", "lightning_rod"],
    material={"strip": ["_lightning_rod", "lightning_rod"]},
    variants=[
        {"whenMaterial": "none", "ghost": "lit:g_lightning_rod"},
        {"ghost": "lit:g_{material}_lightning_rod"},
    ],
    ghostStates={"lit:facing": {"from": "facing_direction", "type": "int"},
                 "lit:powered": {"from": "powered_bit", "type": "bool"}},
    attrs={"solid": False, "occludes": False, "shape": "lightning_rod"},
    evidence="world: 避雷针朝向与充能状态",
)

# ── 铁轨：平面、斜坡、弯轨与激活贴图 ──
_fam(
    "rail",
    match=["rail", "golden_rail", "powered_rail", "detector_rail", "activator_rail"],
    material={"strip": [], "aliasExact": {"golden_rail": "powered_rail"}},
    variants=[{"ghost": "lit:g_{material}"}],
    ghostStates={"lit:dir": {"from": "rail_direction", "type": "int"},
                 "lit:powered": {"from": "rail_data_bit", "type": "bool"}},
    attrs={"solid": False, "occludes": False, "shape": "rail"},
    evidence="structgen:state_families.rail；普通铁轨 10 种方向，其余轨道 6 种",
)

# ── 红石线：保留平面连接与爬墙连接 ──
_fam(
    "redstone_wire",
    match=["redstone_wire"],
    material={"strip": []},
    variants=[{"ghost": "lit:g_redstone_dust_dot"}],
    ghostStates={f"lit:{face}": {"from": f"redstone_{face}", "type": "string"}
                 for face in ("north", "east", "south", "west")},
    drop=["redstone_signal"],
    attrs={"solid": False, "occludes": False, "shape": "wire"},
    evidence="mcstructure:四向 redstone_*；BP:lit:g_redstone_dust_dot[lit:north/east/south/west]",
)

# ── 漏斗 / 桶 / 观察者 / 熔炉：直推别名之外还要吃状态键 ──
_fam(
    "furnace",
    match=["furnace", "blast_furnace", "smoker"],
    material={"strip": []},
    variants=[{"ghost": "lit:g_{material}_front"}],
    ghostStates={
        "lit:dir": {"from": "minecraft:cardinal_direction", "type": "string",
                    "map": {"north": "north", "east": "east", "south": "south", "west": "west"}},
    },
    attrs={"solid": True, "occludes": True, "shape": "furnace",
           "container": {"kind": "furnace", "slots": 3}, "entityKeys": ["Items"]},
    evidence="world:furnace 只出 minecraft:cardinal_direction（燃烧状态在方块实体）；BP:lit:g_furnace_front[lit:dir,lit:lit]",
)


# ══════════════════════════════════════════════════════════════════════
# 全局丢弃：跨族共享、ghost 侧没有对应能力的源键
# 只写 drop（不写 to）—— 目标 ghost 没有这些状态键，硬写进 state string 会让
# BlockStateResolve 失败。哪些键「本该表达」由 needsFeature 报告。
# ══════════════════════════════════════════════════════════════════════
GLOBAL_DROP = [
    # 基岩 1.26 的水logged 已改为 liquid_detection 组件，源文件里不再出现；保险起见保留
    "waterlogged",
    "powered",
    "powered_bit",
    "powered_long",
    # Java 侧概念，基岩源无此键
    "attached",
    # 轴向：BP 没有 lit:axis，log/pillar 无法表达（needsFeature）
    "pillar_axis",
    # 生长/生态状态：不影响几何
    "persistent",
    "persistent_bit",
    "distance",
    "update_bit",
    "age",
    "berries",
    "bite_counter",
    "bites",
    "bloom",
    "can_summon",
    "conditional_bit",
    "conditional",
    # 液体
    "liquid_depth",
    "liquid_level",
    "level",
    # 其它不影响几何的开关
    "deprecated",
    "disarmed_bit",
    "suspended_bit",
    "attached_bit",
    "in_wall_bit",
    "toggle_bit",
    "covered_bit",
    "snowy",
    "top_slot_bit",
    "extinguished",
    "stripped_bit",
    "crafter_trigger",
    "crafting",
    "occupying",
    "ominous",
    "trial_spawner_state",
    "vault_state",
]


# ══════════════════════════════════════════════════════════════════════
# 精确方块特例：族表达不了的（多状态变体、换名、特殊容器）
# ══════════════════════════════════════════════════════════════════════
def build_blocks(registry: dict) -> dict:
    blocks: dict[str, dict] = {}

    # 空气类：显式指向 generic（v1 行为），避免直推去找 lit:g_air
    for name in ("air", "cave_air", "void_air", "structure_void"):
        blocks[f"minecraft:{name}"] = {"ghost": "lit:g_generic", "note": "空气不显示"}

    # 活塞：facing_direction 0..5 → 6 个朝向 ghost（extended 由 piston_head 方块名区分）
    for base, ghost_base in (("piston", "piston_side"), ("sticky_piston", "sticky_piston")):
        blocks[f"minecraft:{base}"] = {
            "ghost": f"lit:g_{ghost_base}_f1",
            "when": [
                {"if": {"facing_direction": str(i), "extended_bit": "1"},
                 "ghost": f"lit:g_{ghost_base}_extended_f{i}"}
                for i in range(6)
            ] + [
                {"if": {"facing_direction": str(i)}, "ghost": f"lit:g_{ghost_base}_f{i}"}
                for i in range(6)
            ],
            "attrs": {"solid": True, "occludes": False, "shape": "piston"},
            "evidence": "v1:piston 用 piston_side_f0..f5；BP 每个朝向一个 ghost",
        }
    for base, ghost_base in (("piston_head", "piston_head"), ("sticky_piston_head", "sticky_piston_head")):
        blocks[f"minecraft:{base}"] = {
            "ghost": f"lit:g_{ghost_base}_f1",
            "when": [
                {"if": {"facing_direction": str(i)}, "ghost": f"lit:g_{ghost_base}_f{i}"}
                for i in range(6)
            ],
            "attrs": {"solid": True, "occludes": False, "shape": "piston_head"},
            "evidence": "BP:lit:g_piston_head_f0..f5 / sticky_piston_head_f0..f5",
        }
    # 基岩活塞臂碰撞体显示为活塞头。
    for base, ghost_base in (("piston_arm_collision", "piston_head"),
                             ("sticky_piston_arm_collision", "sticky_piston_head")):
        blocks[f"minecraft:{base}"] = {
            "ghost": f"lit:g_{ghost_base}_f1",
            "when": [
                {"if": {"facing_direction": str(i)}, "ghost": f"lit:g_{ghost_base}_f{i}"}
                for i in range(6)
            ],
            "attrs": {"solid": False, "occludes": False, "shape": "piston_head"},
            "evidence": "基岩活塞臂碰撞体，使用同朝向的活塞头模型",
        }

    # 红石元件
    blocks["minecraft:repeater"] = {
        "ghost": "lit:g_powered_repeater",
        "ghostStates": {
            "lit:dir": {"from": "minecraft:cardinal_direction", "type": "string",
                        "map": {"south": 0, "west": 1, "north": 2, "east": 3}},
            "lit:delay": {"from": "repeater_delay", "type": "int"},
        },
        "attrs": {"solid": False, "occludes": False, "shape": "repeater"},
        "evidence": "BP:lit:g_powered_repeater[lit:dir,lit:delay,lit:powered]",
    }
    blocks["minecraft:comparator"] = {
        "ghost": "lit:g_comparator",
        "ghostStates": {
            "lit:dir": {"from": "minecraft:cardinal_direction", "type": "string",
                        "map": {"south": 0, "west": 1, "north": 2, "east": 3}},
            "lit:mode": {"from": "output_subtract_bit", "type": "bool"},
            "lit:powered": {"from": "output_lit_bit", "type": "bool"},
        },
        "attrs": {"solid": False, "occludes": False, "shape": "comparator"},
        "evidence": "BP:lit:g_comparator[lit:dir,lit:mode,lit:powered]",
    }
    for prefix in ("powered", "unpowered"):
        for name in ("repeater", "comparator"):
            base = blocks[f"minecraft:{name}"]
            states = dict(base["ghostStates"])
            if name == "repeater":
                states["lit:powered"] = {"value": int(prefix == "powered")}
            blocks[f"minecraft:{prefix}_{name}"] = {
                **base, "ghost": f"lit:g_{prefix}_{name}", "ghostStates": states,
            }
    faces = ("down", "up", "north", "south", "west", "east")
    blocks["minecraft:observer"] = {
        "ghost": "lit:g_observer_front",
        "ghostStates": {
            "lit:facing": {"from": "minecraft:facing_direction", "type": "string",
                           "map": {face: i for i, face in enumerate(faces)}},
        },
        "attrs": {"solid": True, "occludes": False, "shape": "observer"},
        "evidence": "v1:observer→g_observer_front；BP 单一 geometry.lit_observer",
    }
    for name in ("dropper", "dispenser"):
        blocks[f"minecraft:{name}"] = {
            "ghost": f"lit:g_{name}_front",
            "ghostStates": {"lit:facing": {"from": "facing_direction", "type": "int"}},
            "attrs": {"solid": True, "occludes": True, "shape": "cube",
                      "container": {"kind": name, "slots": 9}, "entityKeys": ["Items"]},
        }
    furnace = FAMILIES["furnace"]
    for name, ghost in (("furnace", "furnace_front"), ("blast_furnace", "blast_furnace_top"),
                        ("smoker", "smoker_top")):
        for lit in (False, True):
            prefix = "lit_" if lit else ""
            blocks[f"minecraft:{prefix}{name}"] = {
                "ghost": f"lit:g_{ghost}",
                "ghostStates": {**furnace["ghostStates"], "lit:lit": {"value": lit}},
                "attrs": furnace["attrs"],
            }
    blocks["minecraft:lever"] = {
        "ghost": "lit:g_lever",
        "ghostStates": {
            "lit:lever_face": {"from": "lever_direction", "type": "string"},
            "lit:open": {"from": "open_bit", "type": "bool"},
        },
        "attrs": {"solid": False, "occludes": False, "shape": "lever"},
        "evidence": "BP:lit:g_lever[lit:lever_face(8 值),lit:open]",
    }
    for name, ghost in (("torch", "torch"), ("wall_torch", "torch"),
                        ("soul_torch", "soul_torch"), ("soul_wall_torch", "soul_torch"),
                        ("redstone_torch", "redstone_torch"), ("redstone_wall_torch", "redstone_torch"),
                        ("unlit_redstone_torch", "unlit_redstone_torch")):
        blocks[f"minecraft:{name}"] = {
            "ghost": f"lit:g_{ghost}",
            "ghostStates": {"lit:dir": {"from": "torch_facing_direction", "type": "string",
                                        "map": {"east": 0, "west": 1, "south": 2, "north": 3,
                                                "top": 4, "unknown": 4}}},
            "attrs": {"solid": False, "occludes": False, "shape": "torch"},
            "evidence": "BDS torch_facing_direction 指向支撑块；top 和 unknown 使用直立模型",
        }
    blocks["minecraft:smooth_quartz"] = {
        "ghost": "lit:g_quartz_block_bottom",
        "drop": ["pillar_axis"],
        "attrs": {"solid": True, "occludes": True, "shape": "full_block"},
        "evidence": "平滑石英六面使用 ghost_quartz_block_bottom",
    }

    # 容器 / 功能性方块（只有形状，没有朝向能力）
    blocks["minecraft:hopper"] = {
        "ghost": "lit:g_hopper_top",
        "ghostStates": {"lit:facing": {"from": "facing_direction", "type": "int"}},
        "attrs": {"solid": True, "occludes": False, "shape": "hopper",
                  "container": {"kind": "hopper", "slots": 5}, "entityKeys": ["Items"]},
        "evidence": "BP:lit:g_hopper_top[lit:facing=0,2,3,4,5]；0 为向下，水平四向使用独立模型",
    }
    blocks["minecraft:barrel"] = {
        "ghost": "lit:g_barrel_top",
        "attrs": {"solid": True, "occludes": True, "shape": "barrel",
                  "container": {"kind": "barrel", "slots": 27}, "entityKeys": ["Items"]},
        "evidence": "v1:barrel→g_barrel_top（full_block）；facing_direction 无状态可表达",
    }
    for name in ("bee_nest", "beehive"):
        blocks[f"minecraft:{name}"] = {
            "ghost": f"lit:g_{name}_front",
            "attrs": {"solid": True, "occludes": True, "shape": "block"},
            "evidence": "BP 用 _front 面命名",
        }
    blocks.update(missing_model_blocks(registry))
    blocks.update(corrected_model_blocks(registry))
    return blocks


def corrected_model_blocks(registry: dict) -> dict:
    entries = {}

    def state(source: str, kind: str = "int", mapping: dict | None = None) -> dict:
        rule = {"from": source, "type": kind}
        if mapping:
            rule["map"] = mapping
        return rule

    def add(name: str, target: str | None = None, **states) -> None:
        ghost = f"lit:g_{target or name}"
        if ghost in registry:
            entries[f"minecraft:{name}"] = {"ghost": ghost, "ghostStates": {
                f"lit:{key}": rule for key, rule in states.items()
            }}

    cardinal = state("minecraft:cardinal_direction", "string")
    horizontal = state("direction")
    axis = state("pillar_axis", "string")
    hanging = state("hanging", "bool")

    add("sculk_sensor", "sculk_sensor_top", phase=state("sculk_sensor_phase"))
    add("azalea_leaves_flowered", "flowering_azalea_leaves")
    add("composter", "composter_top", level=state("composter_fill_level"))
    add("respawn_anchor", "respawn_anchor_top", charge=state("respawn_anchor_charge"))
    add("lectern", "lectern_top", dir=cardinal)
    add("ladder", dir=state("facing_direction"))
    add("bell", "bell_top", dir=horizontal, attachment=state("attachment", "string"))
    add("seagrass", type=state("sea_grass_type", "string"))
    add("soul_lantern", hanging=hanging)
    add("mangrove_propagule", hanging=hanging, stage=state("propagule_stage"))
    add("farmland", moisture=state("moisturized_amount"))
    add("basalt", "basalt_top", axis=axis)
    add("polished_basalt", "polished_basalt_top", axis=axis)
    add("chain", "iron_chain", axis=axis)
    add("iron_chain", axis=axis)
    add("log", axis=axis, wood=state("old_log_type", "string"))
    add("log2", axis=axis, wood=state("new_log_type", "string", {"acacia": "acacia", "dark_oak": "dark_oak",
                                                               "darkoak": "dark_oak"}))
    add("mushroom_stem", faces=state("huge_mushroom_bits"))
    add("turtle_egg", count=state("turtle_egg_count", "string"), cracks=state("cracked_state", "string"))
    add("sea_pickle", count=state("cluster_count"), dead=state("dead_bit", "bool"))
    add("calibrated_sculk_sensor", dir=cardinal, phase=state("sculk_sensor_phase"))
    add("cake", bites=state("bite_counter"))
    add("tripwire_hook", dir=horizontal, attached=state("attached_bit", "bool"), powered=state("powered_bit", "bool"))
    add("portal", "nether_portal", axis=state("portal_axis", "string"))
    add("nether_portal", axis=state("portal_axis", "string"))
    add("frogspawn", "frog_spawn")
    add("crafter", dir=state("orientation", "string"), triggered=state("triggered_bit", "bool"),
        crafting=state("crafting", "bool"))
    add("decorated_pot", dir=horizontal)
    for name in ("pink_petals", "wildflowers", "leaf_litter"):
        add(name, growth=state("growth"), dir=cardinal)
    for name in ("big_dripleaf", "big_dripleaf_stem", "small_dripleaf_block", "small_dripleaf"):
        add(name, "big_dripleaf", dir=cardinal)
    for name in ("copper_torch", "copper_wall_torch"):
        add(name, "copper_torch", dir=state("torch_facing_direction", "string", {
            "top": "top", "unknown": "top", "north": "north", "east": "east", "south": "south", "west": "west",
        }))
    add("rooted_dirt", "dirt_with_roots")
    add("pointed_dripstone", tip=state("dripstone_thickness", "string"), hanging=state("hanging", "bool"))
    for name in ("carved_pumpkin", "lit_pumpkin"):
        add(name, dir=cardinal)
    add("jack_o_lantern", "lit_pumpkin", dir=cardinal)
    add("melon", "melon_block")
    add("spawner", "mob_spawner")
    add("creaking_heart", axis=axis, status=state("creaking_heart_state", "string"))
    add("trial_spawner", stage=state("trial_spawner_state"), ominous=state("ominous", "bool"))
    add("vault", dir=cardinal, status=state("vault_state", "string"), ominous=state("ominous", "bool"))
    add("sculk_shrieker", summon=state("can_summon", "bool"))
    add("sculk_catalyst", bloom=state("bloom", "bool"))
    for name in ("suspicious_sand", "suspicious_gravel"):
        add(name, progress=state("brushed_progress"))
    for liquid in ("water", "lava"):
        for name in (liquid, f"flowing_{liquid}"):
            add(name, f"{liquid}_still", level=state("liquid_depth"))
    add("cocoa", age=state("age"), dir=horizontal)
    add("dirt_path", "grass_path")
    add("end_stone_bricks", "end_bricks")
    add("dried_kelp_block", "dried_kelp_side")
    add("magma_block", "magma")
    add("waxed_copper_block", "waxed_copper")
    for name in ("fire", "soul_fire"):
        add(name, f"{name}_0")
    add("chorus_flower", age=state("age"))
    add("chorus_plant", **{d: state(f"minecraft:connection_{d}", "bool")
                           for d in ("north", "east", "south", "west", "up", "down")})
    add("red_nether_bricks", "red_nether_brick")
    add("shulker_box", "undyed_shulker_box")
    add("stonecutter", "stonecutter_block", dir=cardinal)
    add("stonecutter_block", dir=cardinal)
    add("grindstone", dir=horizontal, attachment=state("attachment", "string"))
    add("potatoes", age=state("growth"))
    add("nether_wart", age=state("age"))
    add("brewing_stand", **{s: state(f"brewing_stand_slot_{s}_bit", "bool") for s in "abc"})
    for name in ("tripwire", "trip_wire"):
        add(name, "tripwire", suspended=state("suspended_bit", "bool"),
            **{d: state(f"minecraft:connection_{d}", "bool") for d in ("north", "east", "south", "west")})
    add("cauldron", level=state("fill_level"), liquid=state("cauldron_liquid", "string"))
    add("lava_cauldron", level=state("fill_level"))
    add("end_portal_frame", dir=cardinal, eye=state("end_portal_eye_bit", "bool"))
    for name in ("melon_stem", "pumpkin_stem"):
        add(name, age=state("growth"), dir=state("facing_direction"))
    add("chiseled_bookshelf", "chiseled_bookshelf_top", dir=horizontal,
        books_lo=state("books_stored", mapping={str(mask): mask % 8 for mask in range(64)}),
        books_hi=state("books_stored", mapping={str(mask): mask // 8 for mask in range(64)}))

    for name in ("campfire", "soul_campfire"):
        add(name, f"{name}_fire", dir=cardinal, out=state("extinguished", "bool"))
    for name in ("anvil", "chipped_anvil", "damaged_anvil", "deprecated_anvil"):
        add(name, f"{name}_top" if name in ("chipped_anvil", "damaged_anvil") else name, dir=cardinal)
    for name, target in (("honey_block", "honey_block_top"), ("ancient_debris", "ancient_debris_top"),
                         ("crafting_table", "crafting_table_top"), ("tnt", "tnt_side"), ("jukebox", "jukebox_top")):
        add(name, target)

    coral_dir = state("coral_fan_direction")
    for name in ("coral_fan", "coral_fan_dead"):
        add(name, dir=coral_dir, color=state("coral_color", "string",
            {color: number for number, color in enumerate(("blue", "pink", "purple", "red", "yellow"))}))
    for species in ("tube", "brain", "bubble", "fire", "horn"):
        for prefix in ("", "dead_"):
            add(f"{prefix}{species}_coral_fan", dir=coral_dir)

    for ghost, meta in registry.items():
        name = ghost.removeprefix("lit:g_")
        if name == "candle" or name.endswith("_candle"):
            add(name, count=state("candles"), lit=state("lit", "bool"))
        elif name == "candle_cake" or name.endswith("_candle_cake"):
            add(name, lit=state("lit", "bool"))
        elif name.endswith(("_log", "_stem", "_hyphae", "_wood")) and "lit:axis" in meta["states"]:
            add(name, axis=axis)
        elif name.endswith("_hanging_sign") and "lit:hanging" in meta["states"]:
            material = name.removesuffix("_hanging_sign")
            add(f"{material}_wall_hanging_sign", name,
                facing=state("facing_direction"), hanging={"value": False})
    return entries


def missing_model_blocks(registry: dict) -> dict:
    """Connect stateful models whose identifiers are outside the regular families."""
    entries = {}

    def add(source: str, target: str, states: dict | None = None, variants: list | None = None) -> None:
        ghost = f"lit:g_{target}"
        if ghost not in registry:
            return
        entry = {"ghost": ghost}
        if states:
            entry["ghostStates"] = {
                f"lit:{dest}": {"from": key, "type": kind} for dest, (key, kind) in states.items()
            }
        if variants:
            entry["when"] = variants
        entries[f"minecraft:{source}"] = entry

    wall_direction = {"dir": ("facing_direction", "int")}
    add("wall_banner", "wall_banner", wall_direction)
    add("standing_banner", "standing_banner", {"dir": ("ground_sign_direction", "int")})
    for name in ("skull", "skeleton_skull", "wither_skeleton_skull"):
        add(name, name, wall_direction)
    for name in ("pale_oak_fence_gate", "cherry_fence_gate", "warped_fence_gate",
                 "crimson_fence_gate", "mangrove_fence_gate", "poplar_fence_gate"):
        add(name, name, {"dir": ("minecraft:cardinal_direction", "string"),
                         "open": ("open_bit", "bool"), "in_wall": ("in_wall_bit", "bool")})
        if f"minecraft:{name}" in entries:
            entries[f"minecraft:{name}"]["ghostStates"]["lit:dir"] = FAMILIES["fence_gate"]["ghostStates"]["lit:dir"]

    add("warped_trapdoor", "warped_trapdoor", {"dir": ("direction", "int")}, [
        {"if": {"open_bit": "1"}, "ghost": "lit:g_warped_trapdoor_open"},
        {"if": {"upside_down_bit": "1"}, "ghost": "lit:g_warped_trapdoor_top"},
    ])
    if "minecraft:warped_trapdoor" in entries:
        entries["minecraft:warped_trapdoor"]["ghostStates"]["lit:dir"]["map"] = {"0": 1, "1": 3, "2": 2, "3": 0}

    pane_variants = []
    for color in ("white", "orange", "magenta", "light_blue", "yellow", "lime", "pink", "gray", "silver",
                  "light_gray", "cyan", "purple", "blue", "brown", "green", "red", "black"):
        target_color = "light_gray" if color == "silver" else color
        pane_variants.append({"if": {"color": color}, "ghost": f"lit:g_{target_color}_stained_glass_pane"})
    add("stained_glass_pane", "stained_glass_pane", variants=pane_variants)
    if "minecraft:stained_glass_pane" in entries:
        entries["minecraft:stained_glass_pane"]["ghostStates"] = _CONN

    for material in ("", "exposed_", "weathered_", "oxidized_"):
        for waxed in ("", "waxed_"):
            copper = f"{waxed}{material}copper"
            add(f"{copper}_chain", f"{copper}_chain", {"axis": ("pillar_axis", "string")})
            add(f"{copper}_lantern", f"{copper}_lantern", {"hanging": ("hanging", "bool")})
            add(f"{copper}_bulb", f"{copper}_bulb",
                {"lit": ("lit", "bool"), "powered": ("powered_bit", "bool")})

    for name, max_age in (("wheat", 7), ("carrots", 7), ("sweet_berry_bush", 3)):
        variants = [{"if": {key: str(age)}, "ghost": f"lit:g_{name}_stage{age}"}
                    for key in ("growth", "age") for age in range(max_age + 1)
                    if f"lit:g_{name}_stage{age}" in registry]
        add(name, name, variants=variants)

    add("dried_ghast", "dried_ghast", {"dir": ("minecraft:cardinal_direction", "string"),
                                      "hydration": ("rehydration_level", "int")})
    add("scaffolding", "scaffolding", {"stability": ("stability", "int")})
    coral_dir = {"dir": ("coral_direction", "int")}
    for name in ("coral_fan_hang", "coral_fan_hang2", "coral_fan_hang3"):
        add(name, name, {**coral_dir, "type": ("coral_hang_type_bit", "bool"),
                         "dead": ("dead_bit", "bool")})
    for material in ("tube", "brain", "bubble", "fire", "horn"):
        for prefix in ("", "dead_"):
            name = f"{prefix}{material}_coral_wall_fan"
            add(name, name, coral_dir)
    return entries


# ══════════════════════════════════════════════════════════════════════
# nameOverrides：状态值把整块换成另一个方块
# ══════════════════════════════════════════════════════════════════════
NAME_OVERRIDES = [
    {
        "match": ["*double_cut_copper_slab"],
        "when": {},
        "ghost": "lit:g_{material}",
        "clearStates": True,
        "evidence": "Bedrock 双切制铜台阶把 double 放在 cut_copper 前",
    },
    {
        "match": ["*_double_slab"],
        "material": {"strip": ["_double_slab"]},
        "when": {},
        "ghost": "lit:g_{material}_slab_double",
        "clearStates": True,
        "evidence": "v1:oak_double_slab→g_oak_slab_double；Bedrock 双台阶是独立方块名",
    },
]


# ══════════════════════════════════════════════════════════════════════
# 输入
# ══════════════════════════════════════════════════════════════════════
def _read_json(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8"))


def load_names() -> tuple[dict[str, set[str]], list[str]]:
    """源名全集 + 每个名观测到的状态键。"""
    keys: dict[str, set[str]] = defaultdict(set)
    data = paths.data_dir()

    observed_path = data / "source" / "mcstructure_observed.json"
    if observed_path.exists():
        observed = _read_json(observed_path)
        for name, states, _count in observed.get("combos", []):
            for key in states:
                keys[name].add(bare(key))

    states_path = data / "source" / "bedrock_states.json"
    if states_path.exists():
        for name, state_keys in _read_json(states_path)["stateKeys"].items():
            for key in state_keys:
                keys[name].add(bare(key))

    catalog = _read_json(data / "source" / "block_names.json")
    for name in catalog["names"] + catalog["bedrockAliases"]:
        keys.setdefault(name, set())

    return keys, sorted(keys)


# ══════════════════════════════════════════════════════════════════════
# 编译
# ══════════════════════════════════════════════════════════════════════
@dataclass
class Report:
    families: int = 0
    blocks: int = 0
    globals: int = 0
    overrides: int = 0
    needs_ghost: int = 0
    needs_feature: int = 0
    exact: int = 0
    family_fallback: int = 0
    generic: int = 0
    exact_pct: float = 0.0
    generic_pct: float = 0.0
    generic_top: list = field(default_factory=list)
    notes: list = field(default_factory=list)


def _material(name: str, fam: dict) -> str:
    short = bare(name).lower()
    spec = fam.get("material") or {}
    for strip in spec.get("strip") or []:
        if strip and short.endswith(strip):
            short = short[: -len(strip)]
            break
    exact = spec.get("aliasExact") or {}
    if short in exact:
        short = exact[short]
    for old, new in (spec.get("alias") or {}).items():
        short = short.replace(old, new)
    return short


def _match_index(families: dict) -> list:
    """(pattern 长度, 族名, pattern) 降序 —— 全局最长匹配优先。"""
    pairs = []
    for fam_name, fam in families.items():
        for pattern in fam.get("match") or []:
            pairs.append((len(pattern), fam_name, pattern))
    pairs.sort(key=lambda item: (-item[0], item[1]))
    return pairs


def _owner(name: str, index: list) -> str:
    short = bare(name).lower()
    for _length, fam_name, pattern in index:
        if match_pattern(pattern, short):
            return fam_name
    return ""


# 这些键丢了会「看得见」：需要 ghost 侧补状态能力（needsFeature 里标 visual=true）
VISUAL_KEYS = {
    "facing_direction", "direction", "torch_facing_direction", "ground_sign_direction",
    "growth", "height", "candles", "lit", "hanging", "pillar_axis", "rail_direction",
    "liquid_depth", "head_piece_bit", "repeater_delay", "lever_direction", "multi_face_direction_bits",
    "upper_block_bit", "vertical_half", "wall_post_bit", "connection_east", "connection_north",
    "connection_south", "connection_west", "open_bit", "upside_down_bit",
}


def collect_mapped_keys(blocks: dict) -> set[str]:
    """族 + blocks 里已经用过（映射或显式丢弃）的源键。"""
    mapped: set[str] = set()
    for fam in FAMILIES.values():
        for rule in (fam.get("ghostStates") or {}).values():
            mapped.add(bare(str(rule.get("from", ""))).lower())
        for key in fam.get("drop") or []:
            mapped.add(bare(key).lower())
    for entry in blocks.values():
        for rule in (entry.get("ghostStates") or {}).values():
            mapped.add(bare(str(rule.get("from", ""))).lower())
        for key in entry.get("drop") or []:
            mapped.add(bare(key).lower())
    return mapped


def residual_keys(name_keys: dict[str, set[str]], blocks: dict) -> "OrderedDict[str, dict]":
    """观测到、但族/blocks/全局都没管的源键 → 自动进 global.drop，并记为 needsFeature。"""
    mapped = collect_mapped_keys(blocks)
    known_global = {bare(k).lower() for k in GLOBAL_DROP}
    counts: Counter = Counter()
    samples: dict[str, list[str]] = defaultdict(list)
    for name in sorted(name_keys):          # 排序遍历：避免 set 迭代序受 PYTHONHASHSEED 影响
        for key in sorted(name_keys[name]):
            short_key = bare(key).lower()
            if short_key in mapped or short_key in known_global:
                continue
            counts[short_key] += 1
            if len(samples[short_key]) < 3:
                samples[short_key].append(name)
    out: "OrderedDict[str, dict]" = OrderedDict()
    for key in sorted(counts, key=lambda k: (-counts[k], k)):
        count = counts[key]
        out[key] = {
            "drop": True,
            "auto": True,
            "observations": count,
            "samples": samples[key],
            "visual": key in VISUAL_KEYS,
        }
    return out


def compile_table(registry: dict, name_keys: dict[str, set[str]], names: list[str]) -> tuple[dict, dict]:
    registered = set(registry)
    blocks = build_blocks(registry)
    families_out: "OrderedDict[str, dict]" = OrderedDict()
    needs_ghost: list[dict] = []
    claimed: set[str] = set()

    index = _match_index(FAMILIES)
    override_hit: set[str] = set()
    for name in names:
        short = bare(name).lower()
        if any(match_pattern(p, short) for rule in NAME_OVERRIDES for p in rule.get("match") or []):
            override_hit.add(name)

    owned: dict[str, list[str]] = defaultdict(list)
    for name in names:
        if name in override_hit or name in blocks:
            continue  # 先被 nameOverrides 换掉的方块不再算族需求（如 *_double_slab）
        fam_name = _owner(name, index)
        if fam_name:
            owned[fam_name].append(name)

    for fam_name, fam in FAMILIES.items():
        matched = owned.get(fam_name) or []
        if not matched:
            continue
        materials = sorted({_material(n, fam) for n in matched})
        expected: list[str] = []
        missing: list[str] = []
        state_keys = list((fam.get("ghostStates") or {}).keys())
        for material in materials:
            for variant in fam.get("variants") or []:
                req = variant.get("whenMaterial")
                if req == "any" and not material:
                    continue
                if req == "none" and material:
                    continue
                template = str(variant.get("ghost", ""))
                if material:
                    ghost = template.replace("{material}", material)
                else:
                    ghost = str(variant.get("ghostNoMaterial") or template.replace("_{material}", ""))
                if "{" in ghost:
                    continue
                if ghost not in expected:
                    expected.append(ghost)
                if ghost not in registered and ghost not in missing:
                    missing.append(ghost)
                    needs_ghost.append({
                        "ghost": ghost,
                        "family": fam_name,
                        "states": state_keys,
                        "variantWhen": variant.get("when") or {},
                        "reason": "family-ghost-missing",
                    })
        variants = fam.get("variants") or []
        base_variant = next((v for v in variants if not v.get("when") and not v.get("whenMaterial")), None)
        families_out[fam_name] = {
            "match": fam.get("match") or [],
            "material": fam.get("material") or {},
            "ghost": (base_variant or {}).get("ghost", (variants or [{}])[-1].get("ghost", "")),
            "variants": variants,
            "ghostStates": fam.get("ghostStates") or {},
            "drop": fam.get("drop") or [],
            "attrs": fam.get("attrs") or {},
            "evidence": fam.get("evidence") or "",
            "expectedGhosts": len(expected),
            "presentGhosts": len(expected) - len(missing),
            "needsGhost": missing,
        }
        claimed.update(matched)

    global_rules: "OrderedDict[str, dict]" = OrderedDict()
    for key in GLOBAL_DROP:
        global_rules[key] = {"drop": True}
    residual = residual_keys(name_keys, blocks)
    for key, rule in residual.items():
        global_rules[key] = rule
    needs_feature = [
        {
            "key": key,
            "family": next((fam_name for fam_name, fam in FAMILIES.items()
                            if any(bare(str(r.get("from", ""))).lower() == key
                                   for r in (fam.get("ghostStates") or {}).values())), ""),
            "visual": rule["visual"],
            "observations": rule["observations"],
            "samples": rule["samples"],
            "reason": "ghost 侧没有对应状态键，已 drop",
        }
        for key, rule in residual.items() if rule["visual"]
    ]

    table = {
        "schema": SCHEMA,
        "target": TARGET,
        "bedrockVersion": BEDROCK_VERSION,
        "blockVersion": BLOCK_VERSION,
        "default": "lit:g_generic",
        "valueAliases": {"bool": ["0", "1", "false", "true"]},
        "kinds": {
            "Exact": "第 1/2/3 层命中（nameOverrides / blocks / direct）",
            "FamilyFallback": "第 4 层族骨架推出来的（材质名与源名不完全同名，例如 darkoak → dark_oak）",
            "Generic": "未命中，或目标 ghost 未注册（诚实失败，不做跨族冒充）",
        },
        "direct": {
            "template": "lit:g_{bare}",
            "aliasSuffixes": ["", "_top", "_front", "_side"],
            "exclude": ["air", "cave_air", "void_air", "structure_void"],
        },
        "families": families_out,
        "blocks": blocks,
        "global": global_rules,
        "nameOverrides": NAME_OVERRIDES,
    }
    return table, {"needsGhost": needs_ghost, "needsFeature": needs_feature, "claimed": sorted(claimed)}


# ── ghostAttrs：从 BP geometry 推语义属性 ──
_SHAPE_BY_GEOMETRY = {
    "minecraft:geometry.full_block": "block",
    "geometry.lit_stairs": "stairs",
    "geometry.lit_stairs_up": "stairs",
    "geometry.lit_slab": "slab",
    "geometry.lit_slab_top": "slab",
    "geometry.lit_cross": "cross",
    "geometry.lit_door": "door",
    "geometry.lit_door_open": "door",
    "geometry.lit_trapdoor": "trapdoor",
    "geometry.lit_trapdoor_open": "trapdoor",
    "geometry.lit_carpet": "carpet",
    "geometry.lit_fence_gate": "fence_gate",
    "geometry.lit_hopper": "hopper",
    "geometry.lit_torch": "torch",
    "geometry.lit_lantern": "lantern",
    "geometry.lit_chain": "chain",
    "geometry.lit_closed_chest": "chest",
    "geometry.lit_furnace_faces": "furnace",
    "geometry.lit_comparator": "comparator",
    "geometry.lit_repeater": "repeater",
    "geometry.lit_observer": "observer",
    "geometry.lit_ladder": "ladder",
    "geometry.lit_daylight_detector": "daylight_detector",
    "geometry.lit_redstone_dust": "wire",
    "geometry.lit_fire": "fire",
    "geometry.lit_lever": "lever",
    "geometry.lit_composter": "composter",
    "geometry.lit_dispenser": "dispenser",
    "geometry.lit_dropper": "dropper",
    **{f"geometry.lit_missing_{name}": shape for name, shape in (
        ("wall", "wall"), ("fence", "fence"), ("glass_pane", "pane"), ("metal_bars", "bars"),
        ("standing_sign", "sign"), ("wall_sign", "sign"), ("hanging_sign", "sign"),
        ("standing_banner", "banner"), ("wall_banner", "banner"),
        ("lantern", "lantern"), ("button", "button"), ("pressure_plate", "pressure_plate"),
        ("chain", "chain"), ("shelf", "shelf"), ("crop_rows", "crop"), ("berry_bush", "crop"),
        ("bed_foot", "bed"), ("wall_coral_fan", "coral_fan"), ("dried_ghast", "dried_ghast"),
        ("scaffolding", "scaffolding"),
    )},
    **{f"geometry.lit_fixed_{name}": shape for name, shape in (
        ("bamboo_fence", "fence"), ("sculk_sensor", "sculk_sensor"), ("candles", "candle"),
        ("composter", "composter"), ("honey_block", "block"), ("flower_pot", "flower_pot"),
        ("lectern", "lectern"), ("campfire", "campfire"), ("soul_lantern", "lantern"),
        ("bell", "bell"), ("coral_fan", "coral_fan"), ("seagrass", "cross"),
        ("rail", "rail"), ("anvil", "anvil"), ("iron_chain", "chain"),
        ("chiseled_bookshelf", "block"), ("mangrove_propagule", "cross"),
        ("farmland", "farmland"), ("melon_stem", "crop"), ("pumpkin_stem", "crop"),
    )},
    **{f"geometry.lit_round2_{name}": shape for name, shape in (
        ("turtle_egg", "egg"), ("sea_pickle", "sea_pickle"), ("conduit", "conduit"),
        ("heavy_core", "heavy_core"), ("calibrated_sculk_sensor", "sculk_sensor"),
        ("cake", "cake"), ("candle_cake", "cake"), ("copper_chest", "chest"),
        ("lightning_rod", "lightning_rod"), ("copper_golem_statue", "statue"), ("copper_torch", "torch"),
        ("azalea", "plant"), ("flowering_azalea", "plant"), ("tripwire_hook", "tripwire_hook"),
        ("portal", "portal"), ("standing_sign", "sign"), ("hanging_sign", "sign"),
        ("spore_blossom", "plant"), ("pink_petals", "plant"), ("wildflowers", "plant"),
        ("frog_spawn", "plant"), ("crafter", "block"), ("decorated_pot", "decorated_pot"),
        ("leaf_litter", "plant"), ("big_dripleaf", "plant"),
        ("pointed_dripstone", "spike"), ("sculk_shrieker", "sculk_shrieker"),
        ("cocoa", "crop"), ("grass_path", "path"), ("chorus_flower", "chorus"), ("chorus_plant", "chorus"),
        ("undyed_shulker_box", "shulker_box"), ("stonecutter_block", "stonecutter"), ("grindstone", "grindstone"),
        ("potatoes", "crop"), ("nether_wart", "crop"), ("brewing_stand", "brewing_stand"),
        ("enchanting_table", "enchanting_table"), ("tripwire", "wire"), ("cauldron", "cauldron"),
        ("end_gateway", "portal"), ("end_portal", "portal"), ("end_portal_frame", "end_portal_frame"),
        ("dragon_egg", "egg"),
    )},
}
_SOLID_SHAPES = {"block", "stairs", "slab", "chest", "furnace", "hopper", "composter", "dispenser", "dropper",
                 "observer", "barrel", "statue", "shelf", "chorus"}


def build_ghost_attrs(registry: dict) -> dict:
    out = {}
    for ident, meta in registry.items():
        geom = meta.get("geometry") or ""
        if geom.startswith("geometry.lit_piston"):
            shape = "piston"
        elif geom.startswith("geometry.lit_redstone"):
            shape = "wire"
        elif geom.startswith("geometry.lit_missing_") and ident.endswith(("_head", "_skull", ":g_skull")):
            shape = "head"
        elif geom.startswith("geometry.lit_fixed_sandstone_stairs"):
            shape = "stairs"
        elif geom.startswith("geometry.lit_fixed_sandstone_slab"):
            shape = "slab"
        elif geom == "geometry.lit_fluid":
            shape = "fluid"
        else:
            shape = _SHAPE_BY_GEOMETRY.get(geom, "block")
        out[ident] = {
            "shape": shape,
            "geometry": geom,
            "solid": shape in _SOLID_SHAPES,
            "occludes": shape == "block",
            "states": sorted(meta.get("states") or {}),
              "stateDomains": meta.get("states") or {},
        }
    return out


# ── 缺口分析：跑一遍全量名字，收集 Generic ──
def analyze(engine: GhostMapV2, name_keys: dict[str, set[str]]) -> dict:
    generic = Counter()
    by_family: dict[str, Counter] = defaultdict(Counter)
    for name in sorted(name_keys):
        result = engine.resolve(name, {})
        if result.kind == "Generic":
            target = result.wanted or name
            generic[target] += 1
            fam = engine.family_of(name)
            by_family[fam[0] if fam else "<none>"][target] += 1
    return {"generic": generic, "byFamily": {k: dict(v) for k, v in by_family.items()}}


def write(dest: Path | None = None) -> tuple[Path, Path, Report]:
    data = paths.data_dir()
    registry = load_registry(paths.bp_dir())
    name_keys, names = load_names()

    table, extra = compile_table(registry, name_keys, names)
    table["ghostAttrs"] = build_ghost_attrs(registry)

    # 用实测观测集给每条缺口标上「真实触发频次」，方便按优先级补 BP
    engine = GhostMapV2(table, registry)
    observed_path = data / "source" / "mcstructure_observed.json"
    observed: dict[str, dict] = {}
    names_hit: dict[str, set[str]] = defaultdict(set)
    if observed_path.exists():
        for name, states, count in _read_json(observed_path).get("combos", []):
            result = engine.resolve(name, states)
            if result.kind != "Generic":
                continue
            target = result.wanted or name
            slot = observed.setdefault(target, {"combos": 0, "cells": 0})
            slot["combos"] += 1
            slot["cells"] += count
            names_hit[target].add(name)

    needs = extra["needsGhost"]
    for item in needs:
        slot = observed.get(item["ghost"])
        item["observed"] = slot or {"combos": 0, "cells": 0}
        item["sources"] = sorted(names_hit.get(item["ghost"], []))

    # 观测到但族静态展开没算到的（不在族里的散名）也补进清单
    known = {item["ghost"] for item in needs}
    for target, slot in observed.items():
        if target in known or target.startswith("lit:g_generic"):
            continue
        needs.append({
            "ghost": target,
            "family": "",
            "states": [],
            "variantWhen": {},
            "reason": "name-ghost-missing",
            "observed": slot,
            "sources": sorted(names_hit[target]),
        })

    table["needsGhost"] = needs
    table["needsFeature"] = extra["needsFeature"]
    table["stats"] = {
        "families": len(table["families"]),
        "blocks": len(table["blocks"]),
        "global": len(table["global"]),
        "nameOverrides": len(table["nameOverrides"]),
        "rules": len(table["families"]) + len(table["blocks"]) + len(table["global"]) + len(table["nameOverrides"]),
        "expectedGhosts": sum(f["expectedGhosts"] for f in table["families"].values()),
        "needsGhost": len(needs),
        "needsGhostHit": sum(1 for item in needs if item["observed"]["combos"]),
        "sourceNames": len(names),
    }

    dest = dest or (data / "ghost_map_v2.json")
    dest.write_text(json.dumps(table, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")

    missing_doc = {
        "schema": SCHEMA,
        "target": TARGET,
        "note": "补这些 ghost 之后无需改表：族规则已经写好目标 id 与需要声明的状态键。"
                "observed.combos/cells 是 33 个实测样本里的触发量，可用来排优先级。",
        "byFamily": {
            fam: [item["ghost"] for item in needs if item["family"] == fam]
            for fam in sorted({item["family"] for item in needs})
        },
        "needsGhost": sorted(needs, key=lambda item: (-item["observed"]["cells"], -item["observed"]["combos"],
                                                      item["family"], item["ghost"])),
        "needsFeature": table["needsFeature"],
    }
    # 缺口清单是编辑期产物（不进打包目录），与其它 source 数据放一起
    missing_path = data / "source" / "ghost_map_v2.missing.json"
    missing_path.write_text(json.dumps(missing_doc, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")

    report = Report(
        families=len(table["families"]),
        blocks=len(table["blocks"]),
        globals=len(table["global"]),
        overrides=len(table["nameOverrides"]),
        needs_ghost=len(needs),
        needs_feature=len(extra["needsFeature"]),
        notes=[
            f"源名 {len(names)}",
            f"族期望 ghost {table['stats']['expectedGhosts']}",
            f"实测触发的缺口 {table['stats']['needsGhostHit']}",
        ],
    )
    return dest, missing_path, report


def main(argv: list[str] | None = None) -> int:
    dest, missing_path, report = write()
    root = paths.repo_root()
    for path in (dest, missing_path):
        try:
            shown = path.relative_to(root)
        except ValueError:
            shown = path
        print(f"[ok] {shown}")
    print(f"     族 {report.families}｜精确方块 {report.blocks}｜全局 {report.globals}｜换名 {report.overrides}")
    print(f"     规则合计 {report.families + report.blocks + report.globals + report.overrides}")
    print(f"     缺口 ghost {report.needs_ghost}")
    for note in report.notes:
        print(f"     {note}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
