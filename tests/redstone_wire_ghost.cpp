#include "LitematicaBE/mapping/RedstoneWireGhost.h"

#include <array>
#include <cassert>
#include <map>

using namespace litematicabe::mapping;

int main() {
    BedrockBlockState const wire{std::string{kRedstoneWire}, {{"redstone_signal", "12"}}};
    BedrockBlockState const stone{"minecraft:stone", {}};
    BedrockBlockState const repeater{"minecraft:powered_repeater", {{"minecraft:cardinal_direction", "north"}}};
    BedrockBlockState const observer{"minecraft:observer", {{"minecraft:facing_direction", "east"}}};
    std::map<std::array<int, 3>, RedstoneWireNeighbor> neighbors;
    auto const at = [&](int x, int y, int z) -> RedstoneWireNeighbor {
        auto const it = neighbors.find({x, y, z});
        return it == neighbors.end() ? RedstoneWireNeighbor{} : it->second;
    };

    auto states = wire.states;
    assert(hasMissingWireConnections(wire));
    assert(!inferWireConnections(states, at));

    neighbors[{0, 0, -1}] = {&wire, false};
    assert(inferWireConnections(states, at));
    assert((states == StatePairs{{"redstone_signal", "12"}, {"redstone_north", "side"}, {"redstone_south", "side"}}));

    neighbors[{1, 0, 0}] = {&stone, true};
    neighbors[{1, 1, 0}] = {&wire, false};
    neighbors[{-1, -1, 0}] = {&wire, false};
    states = wire.states;
    assert(inferWireConnections(states, at));
    assert((states == StatePairs{{"redstone_signal", "12"}, {"redstone_north", "side"},
                                 {"redstone_east", "up"}, {"redstone_west", "side"}}));

    neighbors[{0, 1, 0}] = {&stone, true};
    states = {{"minecraft:redstone_north", "none"}, {"redstone_east", "none"}};
    assert(inferWireConnections(states, at));
    assert((states == StatePairs{{"minecraft:redstone_north", "none"}, {"redstone_east", "none"},
                                 {"redstone_west", "side"}}));

    states = wire.states;
    states.emplace_back("redstone_north", "none");
    assert(inferWireConnections(states, at));
    assert(trapdoor_detail::property(states, "redstone_east") == "side"); // end extension, not a climb

    assert(connectsToWire(repeater, "south"));
    assert(!connectsToWire(repeater, "east"));
    assert(connectsToWire(observer, "east"));
    assert(!connectsToWire(observer, "west"));
}
