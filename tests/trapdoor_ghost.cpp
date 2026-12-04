#include "LitematicaBE/mapping/TrapdoorGhost.h"

#include <array>
#include <cassert>
#include <limits>
#include <string>

namespace {

void testOrientations() {
    using litematicabe::mapping::trapdoorGhost;
    constexpr std::array faces{"north", "east", "south", "west"};
    constexpr std::array bedrockDirections{"3", "0", "2", "1"};
    constexpr unsigned turnCount = faces.size();
    for (unsigned facing = 0; facing < turnCount; ++facing) {
        for (unsigned turns = 0; turns <= turnCount; ++turns) {
            for (bool top : {false, true}) {
                for (bool open : {false, true}) {
                    auto const id = open ? "lit:g_trapdoor_open" : top ? "lit:g_trapdoor_top" : "lit:g_trapdoor";
                    auto const expected = id + std::string{"[lit:dir="} + std::to_string((facing + turns) % turnCount) + ']';
                    auto const java = trapdoorGhost("minecraft:oak_trapdoor", {
                        {"facing", faces[facing]}, {"half", top ? "top" : "bottom"}, {"open", open ? "true" : "false"}
                    }, false, turns);
                    auto const native = trapdoorGhost("minecraft:trapdoor", {
                        {"minecraft:direction", bedrockDirections[facing]},
                        {"upside_down_bit", top ? "1" : "0"}, {"minecraft:open_bit", open ? "1" : "0"}
                    }, true, turns);
                    auto const mapped = trapdoorGhost("minecraft:trapdoor", {
                        {"minecraft:cardinal_direction", faces[facing]},
                        {"minecraft:upside_down_bit", top ? "true" : "false"}, {"open_bit", open ? "true" : "false"}
                    }, true, turns);
                    assert(java == expected);
                    assert(native == expected);
                    assert(mapped == expected);
                }
            }
        }
    }
}

void testAliasesAndInvalidStates() {
    using namespace litematicabe::mapping;
    assert(trapdoorGhost("minecraft:waxed_weathered_copper_trapdoor", {{"direction", "0"}, {"open_bit", "1"}},
                         true, std::numeric_limits<unsigned>::max()) == "lit:g_waxed_weathered_copper_trapdoor_open[lit:dir=0]");
    assert(trapdoorGhost("minecraft:weathered_copper_trapdoor", {{"direction", "2"}, {"open_bit", "true"}},
                         true, 1) == "lit:g_weathered_copper_trapdoor_open[lit:dir=3]");
    assert(trapdoorGhost("minecraft:iron_trapdoor", {{"direction", "3"}}, true, 1) == "lit:g_iron_trapdoor[lit:dir=1]");
    assert(trapdoorGhost("minecraft:trapdoor", {{"direction", "9"}, {"cardinal_direction", "north"}}, true, 0).empty());
    assert(trapdoorGhost("minecraft:trapdoor", {{"direction", "3"}, {"open_bit", "2"}}, true, 0).empty());
    assert(trapdoorGhost("minecraft:trapdoor", {{"direction", "3"}, {"upside_down_bit", "2"}}, true, 0).empty());
    assert(trapdoorGhost("minecraft:oak_trapdoor", {{"facing", "up"}}, false, 0).empty());
    assert(trapdoorGhost("minecraft:oak_trapdoor", {{"facing", "east"}, {"half", "upper"}}, false, 0).empty());
    assert(trapdoorGhost("minecraft:oak_trapdoor", {}, false, 0).empty());
    assert(!isTrapdoorGhostSource("minecraft:oak_door"));
    assert(!isTrapdoorGhostSource("custom:oak_trapdoor"));
    assert(!isTrapdoorGhostSource("minecraft:unknown_trapdoor"));
}

} // namespace

int main() {
    testOrientations();
    testAliasesAndInvalidStates();
}
