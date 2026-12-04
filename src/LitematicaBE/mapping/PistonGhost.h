#pragma once

#include <array>
#include <string_view>
#include <string>
#include <utility>
#include <vector>

namespace litematicabe::mapping {

// 编号来自资源包模型的正面，不是 StructGen 的放置状态编号。
inline constexpr std::array<std::string_view, 6> kPistonGhostFaces{
    "down", "up", "south", "north", "east", "west"
};

inline constexpr std::string_view rotatePistonFace(std::string_view face, unsigned turns) {
    constexpr std::array<std::string_view, 4> clockwise{"north", "east", "south", "west"};
    for (unsigned i = 0; i < clockwise.size(); ++i) {
        if (clockwise[i] == face) return clockwise[(i + turns) % clockwise.size()];
    }
    return face;
}

using GhostProperties = std::vector<std::pair<std::string, std::string>>;

inline std::string pistonGhost(std::string_view name, GhostProperties const& states, bool bedrock, unsigned turns) {
    if (!name.starts_with("minecraft:")) return {};
    name.remove_prefix(std::string_view("minecraft:").size());
    bool const base = name == "piston" || name == "sticky_piston";
    bool const head = name == "piston_head" || name == "piston_arm_collision" || name == "sticky_piston_arm_collision";
    if (!base && !head) return {};
    auto get = [&](std::string_view key) -> std::string_view {
        for (auto const& [k, v] : states) {
            auto bare = std::string_view(k);
            if (bare.starts_with("minecraft:")) bare.remove_prefix(std::string_view("minecraft:").size());
            if (bare == key) return v;
        }
        return {};
    };
    auto face = get("facing");
    if (bedrock) {
        auto const id = get("facing_direction");
        if (id.size() != 1 || id.front() < '0' || id.front() > '5') return {};
        face = kPistonGhostFaces[id.front() - '0'];
    }
    face = rotatePistonFace(face, turns);
    unsigned model = 0;
    while (model < kPistonGhostFaces.size() && kPistonGhostFaces[model] != face) ++model;
    if (model == kPistonGhostFaces.size()) return {};
    bool const sticky = name.starts_with("sticky_") || get("type") == "sticky";
    auto const extended = get(bedrock ? "extended_bit" : "extended");
    std::string result = head ? (sticky ? "lit:g_sticky_piston_head" : "lit:g_piston_head")
                              : (sticky ? "lit:g_sticky_piston" : "lit:g_piston_side");
    if (base && (extended == "true" || extended == "1")) result += "_extended";
    return result + "_f" + std::to_string(model);
}

// PistonAB 随包的 StructGen 表使用通用六向编号，与投影模型编号不同。
inline std::string structGenPistonGhost(std::string_view mappedName, GhostProperties const& mappedStates,
                                      GhostProperties const& javaStates, unsigned turns) {
    constexpr std::array<std::string_view, 6> faces{"down", "up", "north", "south", "west", "east"};
    std::string_view face;
    for (auto const& [key, value] : mappedStates) {
        if (key == "facing_direction" || key == "minecraft:facing_direction") {
            if (value.size() != 1 || value[0] < '0' || value[0] > '5') return {};
            face = faces[value[0] - '0'];
            break;
        }
    }
    if (face.empty()) return {};
    GhostProperties visual{{"facing", std::string(face)}};
    for (auto const& [key, value] : javaStates) {
        if (key == "extended") visual.emplace_back(key, value);
    }
    auto const name = mappedName.starts_with("minecraft:") ? std::string(mappedName)
                                                          : "minecraft:" + std::string(mappedName);
    return pistonGhost(name, visual, false, turns);
}

} // namespace litematicabe::mapping
