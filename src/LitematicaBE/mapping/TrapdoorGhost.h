#pragma once

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace litematicabe::mapping {
namespace trapdoor_detail {

inline constexpr std::string_view kMinecraftPrefix = "minecraft:";
// BP 中具备底、顶、开三种虚影的材质；橡木沿用无材质前缀的旧 ID。
inline constexpr std::array<std::string_view, 23> kSupportedNames{
    "trapdoor", "oak_trapdoor", "acacia_trapdoor", "bamboo_trapdoor", "birch_trapdoor", "cherry_trapdoor",
    "copper_trapdoor", "crimson_trapdoor", "dark_oak_trapdoor", "exposed_copper_trapdoor", "iron_trapdoor",
    "jungle_trapdoor", "mangrove_trapdoor", "oxidized_copper_trapdoor", "pale_oak_trapdoor", "poplar_trapdoor",
    "spruce_trapdoor", "warped_trapdoor", "waxed_copper_trapdoor", "waxed_exposed_copper_trapdoor",
    "waxed_oxidized_copper_trapdoor", "waxed_weathered_copper_trapdoor", "weathered_copper_trapdoor"
};
using Properties = std::vector<std::pair<std::string, std::string>>;

inline std::string_view property(Properties const& states, std::string_view key) {
    for (auto const& [name, value] : states) {
        auto bare = std::string_view{name};
        if (bare.starts_with(kMinecraftPrefix)) bare.remove_prefix(kMinecraftPrefix.size());
        if (bare == key) return value;
    }
    return {};
}

inline bool bitSet(std::string_view bit) { return bit == "1" || bit == "true"; }
inline bool validBit(std::string_view bit) { return bit.empty() || bit == "0" || bit == "false" || bitSet(bit); }

inline std::string_view facing(trapdoor_detail::Properties const& states, bool bedrock) {
    if (!bedrock) return property(states, "facing");
    auto const direction = property(states, "direction");
    if (direction.empty()) return property(states, "cardinal_direction");
    // 26.60 Probe / state_families.json：活板门数字顺序不同于普通水平 direction。
    constexpr std::array<std::string_view, 4> kBedrockDirections{"east", "west", "south", "north"};
    if (direction.size() != 1 || direction[0] < '0' || direction[0] > '3') return {};
    return kBedrockDirections[direction[0] - '0'];
}

} // namespace trapdoor_detail

inline bool isTrapdoorGhostSource(std::string_view source) {
    using namespace trapdoor_detail;
    if (!source.starts_with(kMinecraftPrefix)) return false;
    source.remove_prefix(kMinecraftPrefix.size());
    return std::find(kSupportedNames.begin(), kSupportedNames.end(), source) != kSupportedNames.end();
}

// SG 转换后的 Java 方块与基岩原生方块均使用 bedrock=true。
inline std::string trapdoorGhost(std::string_view source, trapdoor_detail::Properties const& states, bool bedrock, unsigned turns) {
    using namespace trapdoor_detail;
    if (!isTrapdoorGhostSource(source)) return {};
    source.remove_prefix(kMinecraftPrefix.size());
    if (source == "oak_trapdoor") source = "trapdoor";

    auto const open = property(states, bedrock ? "open_bit" : "open");
    if (!validBit(open)) return {};
    auto const half = property(states, bedrock ? "upside_down_bit" : "half");
    if (bedrock ? !validBit(half) : (!half.empty() && half != "top" && half != "bottom")) return {};
    bool const top = bedrock ? bitSet(half) : half == "top";

    // BP lit:dir 顺序为 N/E/S/W。打开时板贴在 facing 的反侧；关闭时仅转纹理。
    constexpr std::array<std::string_view, 4> kClockwise{"north", "east", "south", "west"};
    auto const face = std::find(kClockwise.begin(), kClockwise.end(), facing(states, bedrock));
    if (face == kClockwise.end()) return {};
    auto const dir = (static_cast<unsigned>(face - kClockwise.begin()) + turns % kClockwise.size()) % kClockwise.size();

    std::string result = "lit:g_";
    result.append(source);
    if (bitSet(open)) result += "_open";
    else if (top) result += "_top";
    return result + "[lit:dir=" + std::to_string(dir) + ']';
}

} // namespace litematicabe::mapping
