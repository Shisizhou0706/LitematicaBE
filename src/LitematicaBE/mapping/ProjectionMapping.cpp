#include "LitematicaBE/mapping/ProjectionMapping.h"

#include "LitematicaBE/mapping/GhostMap.h"
#include "LitematicaBE/mapping/PistonGhost.h"
#include "LitematicaBE/mapping/StructGenMap.h"
#include "LitematicaBE/mapping/TrapdoorGhost.h"
#include "LitematicaBE/mapping/FurnaceChestGhost.h"

#include <algorithm>
#include <array>
#include <charconv>

namespace litematicabe::mapping {
namespace {

void setModelState(StatePairs& states, std::string_view name, std::string value) {
    auto found = std::find_if(states.begin(), states.end(), [name](auto const& state) {
        return state.first == name;
    });
    if (found == states.end()) states.emplace_back(name, std::move(value));
    else found->second = std::move(value);
}

void supplyJavaBookshelfStates(StatePairs const& source, StatePairs& bedrock) {
    unsigned mask = 0;
    bool hasSlots = false;
    for (unsigned slot = 0; slot < 6; ++slot) {
        auto const value = trapdoor_detail::property(source, "slot_" + std::to_string(slot) + "_occupied");
        hasSlots |= value == "true" || value == "false";
        if (value == "true") mask |= 1U << slot;
    }
    if (hasSlots) setModelState(bedrock, "books_stored", std::to_string(mask));

    constexpr std::array<std::string_view, 4> directions{"south", "west", "north", "east"};
    auto facing = std::find(directions.begin(), directions.end(), trapdoor_detail::property(source, "facing"));
    if (facing != directions.end()) setModelState(bedrock, "direction", std::to_string(facing - directions.begin()));
}

void rotateModelDirection(std::string_view name, StatePairs& states, unsigned turns) {
    turns %= 4;
    if (!turns) return;
    const bool hasHorizontalConnections = name.ends_with("_wall") || name.ends_with("_fence")
        || name.ends_with("_bars") || name.ends_with("_pane") || name == "minecraft:chorus_plant"
        || name == "minecraft:trip_wire" || name == "minecraft:tripwire";
    const bool hasSixWayFacing = name.ends_with("_sign") || name == "minecraft:wall_banner"
        || name.ends_with("_button") || name.ends_with("_head") || name.ends_with("_skull")
        || name == "minecraft:skull" || name == "minecraft:ladder";
    for (auto& [key, value] : states) {
        std::string_view property = key;
        if (property.starts_with("minecraft:")) property.remove_prefix(10);
        if (hasHorizontalConnections
            && (property.starts_with("connection_") || property.starts_with("wall_connection_type_"))) {
            auto const suffix = key.find_last_of('_') + 1;
            auto const direction = rotatePistonFace(std::string_view{key}.substr(suffix), turns);
            key.replace(suffix, std::string::npos, direction);
            continue;
        }
        if (property == "ground_sign_direction" && (name.ends_with("_sign") || name == "minecraft:standing_banner")) {
            unsigned dir = 0;
            auto const end = value.data() + value.size();
            auto const parsed = std::from_chars(value.data(), end, dir);
            if (parsed.ptr == end && parsed.ec == std::errc{} && dir < 16)
                value = std::to_string((dir + 4 * turns) % 16);
            continue;
        }
        if (property == "pillar_axis" || property == "portal_axis") {
            if (turns % 2 && (value == "x" || value == "z")) value = value == "x" ? "z" : "x";
            continue;
        }
        if (property == "orientation" && name == "minecraft:crafter") {
            auto const separator = value.find('_');
            if (separator != std::string::npos) {
                auto const directions = std::string_view{value};
                std::string rotated{rotatePistonFace(directions.substr(0, separator), turns)};
                rotated += '_';
                rotated += rotatePistonFace(directions.substr(separator + 1), turns);
                value = std::move(rotated);
            }
            continue;
        }
        if (property == "rail_direction" && (name == "minecraft:rail" || name.ends_with("_rail"))) {
            constexpr std::string_view quarterTurn = "1054237896";
            if (value.size() == 1 && value.front() >= '0' && value.front() <= '9') {
                for (unsigned i = 0; i < turns; ++i) value.front() = quarterTurn[value.front() - '0'];
            }
            continue;
        }
        if (property == "coral_fan_direction" && turns % 2
            && (name.ends_with("_coral_fan") || name == "minecraft:coral_fan" || name == "minecraft:coral_fan_dead")) {
            if (value == "0" || value == "1") value = value == "0" ? "1" : "0";
            continue;
        }
        if (property == "cardinal_direction" || property == "torch_facing_direction"
            || (property == "facing_direction" && name == "minecraft:observer")) {
            value = rotatePistonFace(value, turns);
            continue;
        }
        if (property == "lever_direction" && name == "minecraft:lever") {
            // 顶装、底装拉杆记录的是轴，每转 90° 交换一次。
            constexpr std::string_view ns = "north_south", ew = "east_west";
            if (turns % 2 && value.ends_with("_north_south")) value.replace(value.size() - ns.size(), ns.size(), ew);
            else if (turns % 2 && value.ends_with("_east_west")) value.replace(value.size() - ew.size(), ew.size(), ns);
            else value = rotatePistonFace(value, turns);
            continue;
        }
        std::string_view clockwise;
        if (property == "weirdo_direction" && name.ends_with("_stairs")) clockwise = "3021";
        if (property == "coral_direction"
            && (name.ends_with("_coral_wall_fan") || name.starts_with("minecraft:coral_fan_hang"))) clockwise = "3021";
        if (property == "direction" && (name == "minecraft:bed" || name == "minecraft:bell"
            || name == "minecraft:chiseled_bookshelf" || name == "minecraft:tripwire_hook"
            || name == "minecraft:decorated_pot" || name == "minecraft:cocoa"
            || name == "minecraft:grindstone")) clockwise = "0123";
        if (property == "facing_direction"
            && (hasSixWayFacing || name == "minecraft:dropper" || name == "minecraft:dispenser"
                || name == "minecraft:hopper" || name == "minecraft:melon_stem" || name == "minecraft:pumpkin_stem"
                || name == "minecraft:lightning_rod" || name.ends_with("_lightning_rod")))
            clockwise = "2534"; // 北、东、南、西；0 和 1 为垂直方向。
        if (value.size() != 1 || clockwise.empty()) continue;
        auto const index = clockwise.find(value[0]);
        if (index != std::string_view::npos) value[0] = clockwise[(index + turns % 4) % 4];
    }
}

} // namespace

std::string projectionState(std::string_view source, StatePairs const& properties, bool bedrock, unsigned turns) {
    auto& ghosts = GhostMap::getInstance();
    if (bedrock) {
        // 流动液体与静态液体共用虚影；仅显示侧改名，放置保留原始 ID。
        if (source == "minecraft:flowing_water") source = "minecraft:water";
        if (source == "minecraft:flowing_lava") source = "minecraft:lava";
        if (auto ghost = trapdoorGhost(source, properties, true, turns); !ghost.empty()) return ghost;
        if (auto ghost = furnaceChestGhost(source, properties, true, turns); !ghost.empty()) return ghost;
        auto const piston = pistonGhost(source, properties, true, turns);
        if (!piston.empty()) return piston;
        if (source.ends_with("_stairs")) {
            for (auto const& [key, value] : properties) {
                if ((key == "weirdo_direction" || key == "minecraft:weirdo_direction") &&
                    (value.size() != 1 || value.front() < '0' || value.front() > '3')) {
                    return {}; // 旧保存写出的打包值不是有效朝向，不能画成默认方向。
                }
            }
        }
        auto states = properties;
        rotateModelDirection(source, states, turns);
        return ghosts.resolveStateString(source, states);
    }
    auto target = StructGenMap::getInstance().map(buildStateText(source, properties));
    if (!target || target->kind != StructGenMap::Kind::Mapped) return {};
    auto name = target->name.find(':') == std::string::npos ? "minecraft:" + target->name : target->name;
    // Java stone_stairs is smooth stone. The same ID in the Bedrock palette is cobblestone.
    if (source == "minecraft:stone_stairs" && name == source) name = "minecraft:normal_stone_stairs";
    auto& states = target->states;
    if (source == "minecraft:chiseled_bookshelf" && name == source) supplyJavaBookshelfStates(properties, states);
    if (source == "minecraft:scaffolding" && name == source) {
        // Java 的 bottom 直接描述底部横档，投影只借用 stability 的显隐条件。
        auto const bottom = trapdoor_detail::property(properties, "bottom");
        if (bottom == "true" || bottom == "false") setModelState(states, "stability", bottom == "true" ? "1" : "0");
    }
    if (source == "minecraft:ladder" && name == source) {
        // 旧 SG 状态表只收录了默认值，直接从蓝图保留梯子的四个水平方向。
        constexpr std::array<std::string_view, 4> facings{"north", "south", "west", "east"};
        auto facing = std::find(facings.begin(), facings.end(), trapdoor_detail::property(properties, "facing"));
        if (facing != facings.end())
            setModelState(states, "facing_direction", std::to_string(2 + (facing - facings.begin())));
    }
    if (auto ghost = trapdoorGhost(name, states, true, turns); !ghost.empty()) return ghost;
    if (auto ghost = furnaceChestGhost(name, states, true, turns); !ghost.empty()) return ghost;
    if (source == "minecraft:piston" || source == "minecraft:sticky_piston" || source == "minecraft:piston_head") {
        auto const piston = structGenPistonGhost(name, states, properties, turns);
        if (!piston.empty()) return piston;
    }
    rotateModelDirection(name, states, turns);
    auto mapped = ghosts.resolve(name, states);
    // 旧模型索引可能沿用源名，但状态始终来自 SG。
    if (!mapped.matched && name != source) mapped = ghosts.resolve(source, states);
    if (mapped.ghost.find('[') != std::string::npos) return mapped.ghost;
    return buildStateText(mapped.ghost, mapped.extraStates);
}

} // namespace litematicabe::mapping
