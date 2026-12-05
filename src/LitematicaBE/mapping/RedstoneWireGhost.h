#pragma once

#include "LitematicaBE/mapping/JavaBlockMap.h"
#include "LitematicaBE/mapping/PistonGhost.h"
#include "LitematicaBE/mapping/TrapdoorGhost.h"

#include <algorithm>
#include <array>

namespace litematicabe::mapping {

inline constexpr std::string_view kRedstoneWire = "minecraft:redstone_wire";
inline constexpr std::array<std::string_view, 4> kRedstoneWireKeys{
    "redstone_north", "redstone_east", "redstone_south", "redstone_west"
};

inline bool hasMissingWireConnections(BedrockBlockState const& block) {
    return block.name == kRedstoneWire && std::ranges::any_of(kRedstoneWireKeys, [&](auto key) {
        return trapdoor_detail::property(block.states, key).empty();
    });
}

struct RedstoneWireNeighbor {
    BedrockBlockState const* block{};
    bool occludes{};

    [[nodiscard]] bool isWire() const { return block && block->name == kRedstoneWire; }
};

inline bool connectsToWire(BedrockBlockState const& block, std::string_view direction) {
    using trapdoor_detail::property;
    auto name = std::string_view{block.name};
    if (!name.starts_with("minecraft:")) return false;
    if (name == kRedstoneWire) return true;
    if (name.ends_with("repeater") || name.ends_with("comparator")) {
        auto facing = property(block.states, "cardinal_direction");
        auto const legacy = property(block.states, "direction");
        constexpr std::array<std::string_view, 4> legacyFaces{"south", "west", "north", "east"};
        if (facing.empty() && legacy.size() == 1 && legacy.front() >= '0' && legacy.front() <= '3') {
            facing = legacyFaces[legacy.front() - '0'];
        }
        return facing == direction || facing == rotatePistonFace(direction, 2);
    }
    if (name == "minecraft:observer" || name == "minecraft:piston" || name == "minecraft:sticky_piston") {
        auto facing = property(block.states, "facing_direction");
        constexpr std::array<std::string_view, 6> faces{"down", "up", "north", "south", "west", "east"};
        if (facing.size() == 1 && facing.front() >= '0' && facing.front() <= '5') {
            auto const index = facing.front() - '0';
            facing = name == "minecraft:observer" ? faces[index] : kPistonGhostFaces[index];
        }
        return name == "minecraft:observer" ? facing == direction
                                             : !facing.empty() && facing != rotatePistonFace(direction, 2);
    }
    name.remove_prefix(std::string_view{"minecraft:"}.size());
    return name.ends_with("_button") || name.ends_with("_pressure_plate") || name == "lever"
        || name == "redstone_block" || name == "redstone_torch" || name == "unlit_redstone_torch"
        || name == "tripwire_hook" || name == "detector_rail" || name == "daylight_detector"
        || name == "daylight_detector_inverted" || name == "target" || name == "bell"
        || name == "jukebox" || name == "lectern" || name == "sculk_sensor"
        || name == "calibrated_sculk_sensor" || name == "lightning_rod";
}

// `neighborAt` reads relative positions in the schematic's original orientation.
template <class NeighborAt>
bool inferWireConnections(StatePairs& states, NeighborAt const& neighborAt) {
    constexpr std::array<std::array<int, 2>, 4> offsets{{{0, -1}, {1, 0}, {0, 1}, {-1, 0}}};
    constexpr std::array<std::string_view, 4> faces{"north", "east", "south", "west"};
    std::array<std::string_view, 4> connections;
    std::array<bool, 4> missing;
    auto const blockedAbove = neighborAt(0, 1, 0).occludes;
    for (std::size_t i = 0; i < faces.size(); ++i) {
        auto const stored = trapdoor_detail::property(states, kRedstoneWireKeys[i]);
        missing[i] = stored.empty();
        connections[i] = stored;
        if (!missing[i]) continue;

        auto const [x, z] = offsets[i];
        auto const side = neighborAt(x, 0, z);
        if (side.block && connectsToWire(*side.block, faces[i])) {
            connections[i] = "side";
        } else if (!blockedAbove && side.block && neighborAt(x, 1, z).isWire()) {
            connections[i] = "up";
        } else if (!side.occludes && neighborAt(x, -1, z).isWire()) {
            connections[i] = "side";
        } else {
            connections[i] = "none";
        }
    }
    // Wire ends draw a straight line through their one neighbor axis.
    auto const attached = [](auto connection) { return connection == "side" || connection == "up"; };
    if (std::ranges::count_if(connections, attached) == 1) {
        auto const opposite = (std::ranges::find_if(connections, attached) - connections.begin() + 2) % faces.size();
        if (missing[opposite]) connections[opposite] = "side";
    }

    bool changed = false;
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (!missing[i] || connections[i] == "none") continue;
        states.emplace_back(kRedstoneWireKeys[i], connections[i]);
        changed = true;
    }
    return changed;
}

} // namespace litematicabe::mapping
