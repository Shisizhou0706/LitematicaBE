#include "LitematicaBE/core/place/AssistState.h"

#include <cstdlib>
#include <iostream>
#include <map>
#include <variant>

namespace {

using namespace litematicabe::core::place;
using Value = std::variant<bool, int, std::string_view, std::monostate>;
using States = std::map<std::string_view, Value>;

bool allows(States const& target, States const& baseline) {
    return onlyAssistGeometryDiffers(target, baseline,
        [](Value const& value) { return !std::holds_alternative<std::monostate>(value); },
        [](Value const& a, Value const& b) { return a.index() == b.index(); });
}

void expect(bool passed, std::string_view text) {
    if (passed) return;
    std::cerr << "FAIL: " << text << '\n';
    std::exit(EXIT_FAILURE);
}

} // namespace

int main() {
    expect(allows({}, {}), "stateless block");
    expect(allows({{"weirdo_direction", 3}, {"upside_down_bit", true}},
                  {{"weirdo_direction", 0}, {"upside_down_bit", false}}), "stair orientation and half");
    expect(allows({{"minecraft:vertical_half", std::string_view{"top"}}},
                  {{"minecraft:vertical_half", std::string_view{"bottom"}}}), "slab vertical half");
    expect(allows({{"facing_direction", 2}, {"powered_bit", false}},
                  {{"facing_direction", 0}, {"powered_bit", false}}), "leave power at vanilla value");
    for (auto const key : {"waterlogged", "waterlogged_bit", "respawn_anchor_charge", "powered_bit",
                           "redstone_signal", "brewing_stand_slot_a_bit", "composter_fill_level",
                           "candles", "growth", "lit", "unknown_future_state", "addon:direction"}) {
        expect(!allows({{key, 1}}, {{key, 0}}), key);
    }
    expect(!allows({{"facing_direction", 1}}, {{"facing_direction", true}}), "different scalar types");
    expect(!allows({{"facing_direction", 1}}, {}), "missing key");
    expect(!allows({{"facing_direction", std::monostate{}}}, {{"facing_direction", std::monostate{}}}),
           "non-scalar state");
    for (auto const name : {"minecraft:water", "minecraft:bubble_column", "minecraft:respawn_anchor",
                            "minecraft:lit_furnace", "minecraft:powered_repeater", "minecraft:piston_arm_collision",
                            "minecraft:double_stone_block_slab", "minecraft:copper_double_slab", "addon:oak_stairs"}) {
        expect(!isAssistBlockName(name), name);
    }
    expect(isAssistBlockName("minecraft:oak_stairs"), "oak stairs");
    expect(isAssistBlockName("minecraft:piston"), "piston base");
    std::cout << "assist_state: PASS\n";
}
