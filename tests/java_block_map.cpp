#include "LitematicaBE/mapping/JavaBlockMap.h"
#include "LitematicaBE/mapping/RedstonePlacement.h"

#include <iostream>
#include <stdexcept>

using namespace litematicabe::mapping;

void check(bool ok, std::string_view message) {
    if (!ok) throw std::runtime_error(std::string(message));
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        JavaBlockMap map;
        check(map.map("stone", {}).kind == JavaBlockMap::Kind::Unavailable, "unloaded table");
        if (!map.load(argv[1])) throw std::runtime_error(map.lastError());

        auto const wall = map.map("minecraft:cobblestone_wall", {
            {"north", "tall"}, {"south", "none"}, {"east", "low"}, {"west", "low"},
            {"up", "false"}, {"waterlogged", "true"},
        });
        check(wall.primary.name == "minecraft:cobblestone_wall" && wall.extra
            && wall.extra->name == "minecraft:water" && wall.extra->states == StatePairs{{"liquid_depth", "0"}},
            "waterlogged wall");
        check(wall.primary.states == StatePairs{
            {"wall_connection_type_east", "short"}, {"wall_connection_type_north", "tall"},
            {"wall_connection_type_south", "none"}, {"wall_connection_type_west", "short"}, {"wall_post_bit", "0"},
        }, "all wall connections");
        check(!map.map("oak_stairs", {{"waterlogged", "false"}}).extra
            && !map.map("oak_stairs", {{"waterlogged", "1"}}).extra, "explicit Java waterlogging only");
        auto const stairs = map.map("stone_stairs", {{"facing", "north"}, {"half", "top"}, {"shape", "outer_right"}});
        check(stairs.primary.name == "minecraft:normal_stone_stairs", "stone stair ID");
        check(stairs.primary.states == StatePairs{
            {"minecraft:corner", "outer_right"}, {"upside_down_bit", "1"}, {"weirdo_direction", "3"},
        }, "stair facing and shape");
        auto const oldStairs = map.map("normal_stone_stairs", {{"facing", "north"}, {"half", "top"}, {"shape", "outer_right"}});
        check(oldStairs.primary.name == stairs.primary.name && oldStairs.primary.states == stairs.primary.states,
            "old exported stone stair alias");
        auto const cobble = map.map("cobblestone_stairs", {{"facing", "east"}});
        check(cobble.primary.name == "minecraft:stone_stairs", "native cobblestone stair ID");
        auto const slab = map.map("oak_slab", {{"waterlogged", "false"}, {"type", "double"}});
        check(slab.primary.name == "minecraft:oak_double_slab" && slab.primary.states == StatePairs{
            {"minecraft:vertical_half", "bottom"},
        }, "double slab");
        auto const copper = map.map("waxed_exposed_cut_copper_slab", {{"type", "double"}});
        check(copper.primary.name == "minecraft:waxed_exposed_double_cut_copper_slab"
            && copper.primary.states == StatePairs{{"minecraft:vertical_half", "bottom"}},
            "copper double slab ID and state layout");
        auto const stem = map.map("attached_pumpkin_stem", {{"facing", "east"}});
        check(stem.primary.name == "minecraft:pumpkin_stem" && stem.primary.states == StatePairs{
            {"age", "7"}, {"facing_direction", "5"},
        }, "exact attached stem rule takes precedence");
        auto const book = map.map("chiseled_bookshelf", {
            {"facing", "east"}, {"slot_0_occupied", "true"}, {"slot_1_occupied", "false"}, {"slot_5_occupied", "true"},
        });
        check(book.primary.states == StatePairs{{"books_stored", "33"}, {"direction", "3"}}, "bookshelf bit packing");
        auto const oldBook = map.map("chiseled_bookshelf", {{"facing", "east"}, {"books_stored", "33"}});
        check(oldBook.primary.states == book.primary.states, "old exported bookshelf state");
        check(map.map("piston", {{"facing", "south"}}).primary.states == StatePairs{{"facing_direction", "2"}}
            && map.map("sticky_piston", {{"facing", "east"}}).primary.states == StatePairs{{"facing_direction", "4"}},
            "native piston facing enumeration");
        auto const wallSign = map.map("oak_wall_sign", {{"facing", "west"}});
        check(wallSign.primary.name == "minecraft:wall_sign"
            && wallSign.primary.states == StatePairs{{"facing_direction", "4"}}, "wall sign facing");
        auto const checkStates = [&](std::string_view name, StatePairs const& source, StatePairs const& expected) {
            auto const mapped = map.map(name, source);
            check(mapped.kind == JavaBlockMap::Kind::Mapped && mapped.primary.states == expected
                && mapped.unsupportedKeys.empty(), name);
        };
        checkStates("cake", {{"bites", "4"}}, {{"bite_counter", "4"}});
        for (std::string_view name : {"minecraft:anvil", "minecraft:chipped_anvil", "minecraft:damaged_anvil"}) {
            for (auto const* facing : {"north", "east", "south", "west"}) {
                auto const anvil = map.map(name, {{"facing", facing}});
                check(anvil.kind == JavaBlockMap::Kind::Mapped && anvil.primary.name == name
                    && anvil.primary.states == StatePairs{{"minecraft:cardinal_direction", facing}}
                    && anvil.unsupportedKeys.empty(), name);
            }
        }
        for (auto const& [java, bedrock] : StatePairs{
            {"wall_torch", "torch"}, {"soul_wall_torch", "soul_torch"}, {"copper_wall_torch", "copper_torch"},
            {"redstone_wall_torch", "unlit_redstone_torch"},
        }) {
            for (auto const& [facing, support] : StatePairs{
                {"north", "south"}, {"south", "north"}, {"east", "west"}, {"west", "east"},
            }) {
                StatePairs input{{"facing", facing}};
                if (java == "redstone_wall_torch") input.emplace_back("lit", "false");
                auto const mapped = map.map(java, input);
                check(mapped.primary.name == "minecraft:" + bedrock && mapped.unsupportedKeys.empty()
                    && mapped.primary.states == StatePairs{{"torch_facing_direction", support}}, java);
            }
        }
        auto const litTorch = map.map("redstone_wall_torch", {{"facing", "north"}, {"lit", "true"}});
        check(litTorch.primary.name == "minecraft:redstone_torch" && litTorch.unsupportedKeys.empty()
            && litTorch.primary.states == StatePairs{{"torch_facing_direction", "south"}}, "lit wall torch");
        auto const unlitTorch = map.map("redstone_torch", {{"lit", "false"}});
        check(unlitTorch.primary.name == "minecraft:unlit_redstone_torch" && unlitTorch.unsupportedKeys.empty()
            && unlitTorch.primary.states == StatePairs{{"torch_facing_direction", "top"}}, "unlit floor torch");
        auto const placeTorch = inactiveRedstonePlacement(unlitTorch.primary);
        check(placeTorch && placeTorch->name == "minecraft:redstone_torch"
            && placeTorch->states == unlitTorch.primary.states, "unlit torch uses held item placement");
        check(!inactiveRedstonePlacement(litTorch.primary), "lit torch already uses held item placement");
        checkStates("torch", {}, {{"torch_facing_direction", "top"}});
        checkStates("copper_torch", {{"facing", "east"}}, {{"torch_facing_direction", "east"}});
        checkStates("unlit_redstone_torch", {{"facing", "west"}}, {{"torch_facing_direction", "west"}});
        checkStates("oak_shelf", {{"facing", "east"}, {"powered", "true"}},
            {{"minecraft:cardinal_direction", "east"}, {"powered_bit", "1"}});
        checkStates("nether_portal", {{"axis", "z"}}, {{"portal_axis", "z"}});
        checkStates("lever", {{"facing", "east"}, {"powered", "true"}, {"face", "ceiling"}},
            {{"lever_direction", "down_east_west"}, {"open_bit", "1"}});
        checkStates("stone_button", {{"face", "wall"}, {"facing", "east"}, {"powered", "true"}},
            {{"button_pressed_bit", "1"}, {"facing_direction", "4"}});
        checkStates("oak_button", {{"face", "floor"}, {"facing", "west"}, {"powered", "false"}},
            {{"button_pressed_bit", "0"}, {"facing_direction", "1"}});
        checkStates("cocoa", {{"age", "2"}, {"facing", "east"}}, {{"age", "2"}, {"direction", "3"}});
        checkStates("calibrated_sculk_sensor", {{"facing", "west"}, {"power", "9"}, {"sculk_sensor_phase", "cooldown"}},
            {{"minecraft:cardinal_direction", "west"}, {"sculk_sensor_phase", "2"}});
        checkStates("lightning_rod", {{"facing", "down"}, {"powered", "false"}},
            {{"facing_direction", "0"}, {"powered_bit", "0"}});
        auto const paleSign = map.map("pale_oak_sign", {{"rotation", "11"}});
        check(paleSign.primary.name == "minecraft:pale_oak_standing_sign"
            && paleSign.primary.states == StatePairs{{"ground_sign_direction", "11"}}, "pale oak sign ID");
        for (auto const& [material, target] : StatePairs{
            {"oak", "standing_sign"}, {"spruce", "spruce_standing_sign"}, {"birch", "birch_standing_sign"},
            {"jungle", "jungle_standing_sign"}, {"acacia", "acacia_standing_sign"},
            {"dark_oak", "darkoak_standing_sign"}, {"mangrove", "mangrove_standing_sign"},
            {"cherry", "cherry_standing_sign"}, {"bamboo", "bamboo_standing_sign"},
            {"pale_oak", "pale_oak_standing_sign"}, {"poplar", "poplar_standing_sign"},
            {"crimson", "crimson_standing_sign"}, {"warped", "warped_standing_sign"},
        }) {
            for (int turn = 0; turn < 16; ++turn) {
                auto const rotation = std::to_string(turn);
                auto const sign = map.map(material + "_sign", {{"rotation", rotation}});
                check(sign.primary.name == "minecraft:" + target
                    && sign.primary.states == StatePairs{{"ground_sign_direction", rotation}}, material);
            }
        }
        checkStates("spruce_sign", {{"ground_sign_direction", "9"}}, {{"ground_sign_direction", "9"}});
        checkStates("birch_hanging_sign", {{"rotation", "7"}, {"attached", "true"}},
            {{"attached_bit", "1"}, {"ground_sign_direction", "7"}, {"hanging", "true"}});
        checkStates("poplar_wall_hanging_sign", {{"facing", "east"}}, {{"facing_direction", "5"}, {"hanging", "false"}});
        for (bool active : {true, false}) {
            auto const daylight = map.map("daylight_detector", {{"inverted", active ? "true" : "false"}, {"power", "10"}});
            check(daylight.primary.name == (active ? "minecraft:daylight_detector_inverted" : "minecraft:daylight_detector")
                && daylight.primary.states == StatePairs{{"redstone_signal", "10"}}, "daylight detector inversion and strength");
            auto const placeDaylight = inactiveRedstonePlacement(daylight.primary);
            check(placeDaylight && placeDaylight->name == daylight.primary.name
                && placeDaylight->states == StatePairs{{"redstone_signal", "0"}}, "daylight placement retains inversion");
            for (auto const* facing : {"north", "east", "south", "west"}) {
                auto const comparator = map.map("comparator", {
                    {"facing", facing}, {"mode", active ? "subtract" : "compare"}, {"powered", active ? "true" : "false"},
                });
                check(comparator.primary.name == (active ? "minecraft:powered_comparator" : "minecraft:unpowered_comparator")
                    && comparator.primary.states == StatePairs{
                        {"minecraft:cardinal_direction", facing},
                        {"output_lit_bit", active ? "1" : "0"}, {"output_subtract_bit", active ? "1" : "0"},
                    }, "comparator ID and state");
                auto const placement = inactiveRedstonePlacement(comparator.primary);
                check(active ? (placement && placement->name == "minecraft:unpowered_comparator"
                        && placement->states == StatePairs{
                            {"minecraft:cardinal_direction", facing}, {"output_lit_bit", "0"}, {"output_subtract_bit", "1"},
                        }) : !placement, "comparator placement retains mode and facing");
            }
        }
        auto const prismarine = map.map("prismarine_bricks_stairs", {{"facing", "north"}, {"half", "top"}});
        check(prismarine.primary.name == "minecraft:prismarine_bricks_stairs"
            && prismarine.primary.states == StatePairs{{"upside_down_bit", "1"}, {"weirdo_direction", "3"}},
            "old exported prismarine stair ID");
        auto const repeater = map.map("repeater", {{"delay", "4"}, {"powered", "true"}, {"facing", "east"}, {"locked", "true"}});
        check(repeater.primary.name == "minecraft:powered_repeater", "repeater power ID");
        check(repeater.primary.states == StatePairs{
            {"minecraft:cardinal_direction", "east"}, {"repeater_delay", "3"},
        }, "repeater state");
        auto const placeRepeater = inactiveRedstonePlacement(repeater.primary);
        check(placeRepeater && placeRepeater->name == "minecraft:unpowered_repeater"
            && placeRepeater->states == repeater.primary.states, "repeater placement retains facing and delay");
        auto const observer = map.map("observer", {{"facing", "up"}, {"powered", "true"}});
        check(observer.primary.states == StatePairs{
            {"minecraft:facing_direction", "up"}, {"powered_bit", "1"},
        }, "observer state");
        auto const placeObserver = inactiveRedstonePlacement(observer.primary);
        check(placeObserver && placeObserver->states == StatePairs{
            {"minecraft:facing_direction", "up"}, {"powered_bit", "0"},
        }, "observer placement clears pulse");
        auto const wire = inactiveRedstonePlacement({"minecraft:redstone_wire", {
            {"minecraft:redstone_signal", "12"}, {"redstone_east", "up"},
        }});
        check(wire && wire->states == StatePairs{{"minecraft:redstone_signal", "0"}, {"redstone_east", "up"}},
            "native wire placement retains shape");
        auto const lamp = inactiveRedstonePlacement({"minecraft:lit_redstone_lamp", {}});
        check(lamp && lamp->name == "minecraft:redstone_lamp" && lamp->states.empty(), "native lamp placement");
        for (auto const* lit : {"false", "true"}) {
            auto const javaLamp = map.map("redstone_lamp", {{"lit", lit}});
            auto const placeLamp = inactiveRedstonePlacement(javaLamp.primary);
            check(placeLamp && placeLamp->name == "minecraft:redstone_lamp" && placeLamp->states.empty(),
                "Java lamp placement uses a stateless Bedrock block");
        }
        auto const piston = inactiveRedstonePlacement({"minecraft:sticky_piston", {
            {"extended_bit", "1"}, {"facing_direction", "2"},
        }});
        check(piston && piston->states == StatePairs{{"facing_direction", "2"}}
            && isPistonExtensionBlock(map.map("piston_head", {{"type", "sticky"}}).primary.name),
            "extended piston places its base and retains facing");
        check(!inactiveRedstonePlacement({"minecraft:oak_trapdoor", {{"open_bit", "1"}}})
            && !inactiveRedstonePlacement({"custom:stone_button", {{"button_pressed_bit", "1"}}}),
            "non-redstone and custom states retain their values");
        check(redstonePlacementItemName(placeRepeater->name) == "minecraft:repeater"
            && redstonePlacementItemName("minecraft:powered_comparator") == "minecraft:comparator"
            && redstonePlacementItemName(wire->name) == "minecraft:redstone", "redstone placement item IDs");
        auto const furnace = map.map("furnace", {{"facing", "west"}, {"lit", "true"}});
        check(furnace.primary.name == "minecraft:lit_furnace" && furnace.primary.states == StatePairs{
            {"minecraft:cardinal_direction", "west"},
        }, "lit furnace");
        auto const out = map.map("hopper", {{"facing", "east"}, {"enabled", "false"}, {"unknown", "0"}});
        check(out.primary.states == StatePairs{{"facing_direction", "5"}, {"toggle_bit", "1"}}
            && out.unsupportedKeys == std::vector<std::string>{"unknown"}, "hopper and unmapped property");
        check(map.map("air", {}).kind == JavaBlockMap::Kind::Dropped, "air");
        check(map.map("jigsaw", {}).kind == JavaBlockMap::Kind::Filtered, "jigsaw");
        check(map.map("test:unknown", {}).kind == JavaBlockMap::Kind::Unmapped, "unknown block");
        std::cout << "Java block map regression checks passed\n";
        return 0;
    } catch (std::exception const& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
