#include "LitematicaBE/mapping/ProjectionMapping.h"

#include "LitematicaBE/mapping/BlockStateText.h"
#include "LitematicaBE/mapping/GhostMap.h"
#include "LitematicaBE/mapping/PistonGhost.h"
#include "LitematicaBE/mapping/RedstoneWireGhost.h"
#include "LitematicaBE/mapping/TrapdoorGhost.h"
#include "LitematicaBE/mapping/FurnaceChestGhost.h"

#include <algorithm>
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
        if ((hasHorizontalConnections
             && (property.starts_with("connection_") || property.starts_with("wall_connection_type_")))
            || (name == kRedstoneWire && std::ranges::find(kRedstoneWireKeys, property) != kRedstoneWireKeys.end())) {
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

ProjectionModel prepareProjectionModel(
    std::string_view source, StatePairs const& properties, BedrockBlockState const& target
) {
    if (target.name.empty()) return {};
    ProjectionModel model{target};
    if (source != target.name) model.sourceAlias = source;
    if (source == "minecraft:scaffolding" && target.name == source) {
        // Java 的 bottom 直接描述底部横档，投影只借用 stability 的显隐条件。
        auto const bottom = trapdoor_detail::property(properties, "bottom");
        if (bottom == "true" || bottom == "false") {
            setModelState(model.block.states, "stability", bottom == "true" ? "1" : "0");
        }
    }
    if (source == "minecraft:piston" || source == "minecraft:sticky_piston" || source == "minecraft:piston_head") {
        model.javaPistonStates.emplace_back("extended", trapdoor_detail::property(properties, "extended"));
    }
    return model;
}

std::string projectionState(ProjectionModel const& model, unsigned turns) {
    std::string_view name = model.block.name;
    if (name.empty()) return {};
    if (name == "minecraft:flowing_water") name = "minecraft:water";
    if (name == "minecraft:flowing_lava") name = "minecraft:lava";
    auto const& properties = model.block.states;
    if (auto ghost = trapdoorGhost(name, properties, true, turns); !ghost.empty()) return ghost;
    if (auto ghost = furnaceChestGhost(name, properties, true, turns); !ghost.empty()) return ghost;
    auto const piston = model.javaPistonStates.empty()
        ? pistonGhost(name, properties, true, turns)
        : javaPistonGhost(name, properties, model.javaPistonStates, turns);
    if (!piston.empty()) return piston;
    if (name.ends_with("_stairs")) {
        for (auto const& [key, value] : properties) {
            if ((key == "weirdo_direction" || key == "minecraft:weirdo_direction")
                && (value.size() != 1 || value.front() < '0' || value.front() > '3')) return {};
        }
    }
    auto states = properties;
    if (name == kRedstoneWire) {
        // 旧蓝图可能缺少方向键，补全后查找确定的虚影排列。
        for (auto key : kRedstoneWireKeys) {
            if (trapdoor_detail::property(properties, key).empty()) states.emplace_back(key, "none");
        }
    }
    rotateModelDirection(name, states, turns);
    auto& ghosts = GhostMap::getInstance();
    auto mapped = ghosts.resolve(name, states);
    if (!mapped.matched && !model.sourceAlias.empty()) mapped = ghosts.resolve(model.sourceAlias, states);
    if (mapped.ghost.find('[') != std::string::npos) return mapped.ghost;
    return buildStateText(mapped.ghost, mapped.extraStates);
}

} // namespace litematicabe::mapping
