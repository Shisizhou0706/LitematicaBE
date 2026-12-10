#include "LitematicaBE/mapping/FurnaceChestGhost.h"

#include <cassert>

int main() {
    using litematicabe::mapping::furnaceChestGhost;
    assert(furnaceChestGhost("minecraft:furnace", {{"facing", "north"}, {"lit", "false"}}, false, 0)
           == "lit:g_furnace_front[lit:dir=north,lit:lit=false]");
    assert(furnaceChestGhost("minecraft:furnace", {{"facing", "north"}, {"lit", "true"}}, false, 1)
           == "lit:g_furnace_front[lit:dir=east,lit:lit=true]");
    assert(furnaceChestGhost("minecraft:lit_blast_furnace", {{"minecraft:cardinal_direction", "east"}}, true, 1)
           == "lit:g_blast_furnace_top[lit:dir=south,lit:lit=true]");
    assert(furnaceChestGhost("minecraft:lit_smoker", {{"minecraft:facing_direction", "4"}}, true, 0)
           == "lit:g_smoker_top[lit:dir=west,lit:lit=true]");
    assert(furnaceChestGhost("minecraft:chest", {{"facing", "south"}, {"type", "left"}}, false, 2)
           == "lit:g_chest[lit:dir=north]");
    assert(furnaceChestGhost("minecraft:trapped_chest", {{"minecraft:cardinal_direction", "north"}}, true, 3)
           == "lit:g_trapped_chest[lit:dir=west]");
    assert(furnaceChestGhost("minecraft:ender_chest", {{"cardinal_direction", "west"}}, true, 5)
           == "lit:g_ender_chest[lit:dir=north]");
    assert(furnaceChestGhost("minecraft:ender_chest", {{"facing_direction", "0"}}, true, 0).empty());
    assert(furnaceChestGhost("minecraft:chest", {{"facing", "down"}}, false, 0).empty());
    assert(furnaceChestGhost("minecraft:furnace", {{"lit", "invalid"}}, false, 0).empty());
    assert(furnaceChestGhost("example:furnace", {}, false, 0).empty());
}
