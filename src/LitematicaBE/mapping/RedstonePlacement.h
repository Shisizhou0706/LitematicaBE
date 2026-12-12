#pragma once

#include "LitematicaBE/mapping/JavaBlockMap.h"

#include <cstddef>

class Block;

namespace litematicabe::mapping {

inline bool isPistonExtensionBlock(std::string_view name) {
    return name == "minecraft:piston_head" || name == "minecraft:piston_arm_collision"
        || name == "minecraft:sticky_piston_arm_collision";
}

inline std::string_view redstonePlacementName(std::string_view name) {
    if (name == "minecraft:powered_repeater") return "minecraft:unpowered_repeater";
    if (name == "minecraft:powered_comparator") return "minecraft:unpowered_comparator";
    if (name == "minecraft:lit_redstone_lamp") return "minecraft:redstone_lamp";
    if (name == "minecraft:lit_redstone_ore") return "minecraft:redstone_ore";
    if (name == "minecraft:lit_deepslate_redstone_ore") return "minecraft:deepslate_redstone_ore";
    // 火把使用原版物品放下时的排列，失去输出时才切换到 unlit 变体。
    if (name == "minecraft:unlit_redstone_torch") return "minecraft:redstone_torch";
    return name;
}

inline bool isRedstoneActivationState(std::string_view name, std::string_view key) {
    constexpr std::string_view ns = "minecraft:";
    if (!name.starts_with(ns)) return false;
    name.remove_prefix(ns.size());
    if (key.starts_with(ns)) key.remove_prefix(ns.size());

    if (name.ends_with("_button")) return key == "button_pressed_bit";
    if (name.ends_with("_pressure_plate") || name == "redstone_wire"
        || name == "daylight_detector" || name == "daylight_detector_inverted") return key == "redstone_signal";
    if (name == "copper_bulb" || name.ends_with("_copper_bulb")) return key == "lit" || key == "powered_bit";
    if (name == "observer" || name == "trip_wire" || name == "tripwire_hook" || name == "lectern"
        || name == "lightning_rod" || name.ends_with("_lightning_rod")) return key == "powered_bit";
    if (name == "unpowered_comparator") return key == "output_lit_bit";
    if (name == "unpowered_repeater") return key == "locked";
    if (name == "lever") return key == "open_bit";
    if (name == "golden_rail" || name == "detector_rail" || name == "activator_rail") return key == "rail_data_bit";
    if (name == "dispenser" || name == "dropper") return key == "triggered_bit";
    if (name == "crafter") return key == "crafting" || key == "triggered_bit";
    if (name == "hopper") return key == "toggle_bit";
    if (name == "sculk_sensor" || name == "calibrated_sculk_sensor") return key == "sculk_sensor_phase";
    return false;
}

inline std::optional<BedrockBlockState> inactiveRedstonePlacement(BedrockBlockState const& source) {
    auto const name = redstonePlacementName(source.name);
    bool const separateLitBlock = name == "minecraft:redstone_lamp" || name == "minecraft:redstone_ore"
        || name == "minecraft:deepslate_redstone_ore";
    bool const piston = name == "minecraft:piston" || name == "minecraft:sticky_piston";
    std::optional<BedrockBlockState> target;
    if (name != source.name) target = BedrockBlockState{std::string{name}, source.states};
    for (std::size_t i = source.states.size(); i-- > 0;) {
        auto const& [property, value] = source.states[i];
        auto key = std::string_view{property};
        if (key.starts_with("minecraft:")) key.remove_prefix(std::string_view{"minecraft:"}.size());
        // Java 用 lit 区分亮灭，这些 Bedrock 方块则使用不同 ID。
        bool const remove = (separateLitBlock && key == "lit") || (piston && key == "extended_bit");
        if (!remove && (value == "0" || value == "false" || !isRedstoneActivationState(name, key))) continue;
        if (!target) target = source;
        if (remove) target->states.erase(target->states.begin() + static_cast<std::ptrdiff_t>(i));
        else target->states[i].second = "0";
    }
    return target;
}

inline std::string_view redstonePlacementItemName(std::string_view name) {
    name = redstonePlacementName(name);
    if (name == "minecraft:unpowered_repeater") return "minecraft:repeater";
    if (name == "minecraft:unpowered_comparator") return "minecraft:comparator";
    if (name == "minecraft:redstone_wire") return "minecraft:redstone";
    if (name == "minecraft:trip_wire") return "minecraft:string";
    if (name == "minecraft:daylight_detector_inverted") return "minecraft:daylight_detector";
    return name;
}

// 比较已放下的方块，允许红石在原版更新后改变通电状态。
bool matchesAssistPlacement(::Block const& current, ::Block const& target);

} // namespace litematicabe::mapping
