#pragma once

#include "LitematicaBE/mapping/PistonGhost.h"

namespace litematicabe::mapping {

inline std::string furnaceChestGhost(std::string_view name, GhostProperties const& states, bool bedrock, unsigned turns) {
    constexpr std::string_view vanilla = "minecraft:";
    if (!name.starts_with(vanilla)) return {};
    name.remove_prefix(vanilla.size());

    bool const litVariant = bedrock && name.starts_with("lit_");
    if (litVariant) name.remove_prefix(std::string_view("lit_").size());
    std::string_view ghost;
    bool furnace = true;
    if (name == "furnace") ghost = "lit:g_furnace_front";
    else if (name == "blast_furnace") ghost = "lit:g_blast_furnace_top";
    else if (name == "smoker") ghost = "lit:g_smoker_top";
    else {
        furnace = false;
        if (litVariant) return {};
        if (name == "chest") ghost = "lit:g_chest";
        else if (name == "trapped_chest") ghost = "lit:g_trapped_chest";
        else if (name == "ender_chest") ghost = "lit:g_ender_chest";
        else return {};
    }

    auto const get = [&](std::string_view property) -> std::string_view {
        for (auto const& [key, value] : states) {
            std::string_view bare = key;
            if (bare.starts_with(vanilla)) bare.remove_prefix(vanilla.size());
            if (bare == property) return value;
        }
        return {};
    };
    auto direction = get(bedrock ? "cardinal_direction" : "facing");
    if (bedrock && direction.empty()) {
        // 旧版本非活塞方块的 facing_direction 水平编号。
        constexpr std::array<std::string_view, 4> legacy{"north", "south", "west", "east"};
        auto const id = get("facing_direction");
        if (id.size() == 1 && id.front() >= '2' && id.front() <= '5') direction = legacy[id.front() - '2'];
        else if (!id.empty()) return {};
    }
    if (direction.empty()) direction = "north"; // 无方向的旧蓝图使用投影模型默认朝向。
    if (direction != "north" && direction != "east" && direction != "south" && direction != "west") return {};

    std::string visual(ghost);
    visual += "[lit:dir=";
    visual += rotatePistonFace(direction, turns % 4);
    if (furnace) {
        auto const lit = get("lit");
        if (!bedrock && !lit.empty() && lit != "true" && lit != "false" && lit != "1" && lit != "0") return {};
        visual += litVariant || (!bedrock && (lit == "true" || lit == "1")) ? ",lit:lit=true" : ",lit:lit=false";
    }
    // 不合成相邻箱体；每个源坐标仅显示一个闭合箱模型。
    return visual + "]";
}

} // namespace litematicabe::mapping
