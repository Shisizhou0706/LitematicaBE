#include "LitematicaBE/core/schematic/McstructureFile.h"
#include "LitematicaBE/ghost/BulkPlacementLayers.h"
#include "LitematicaBE/ghost/SurfaceCull.h"

#include <cassert>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace {
namespace sc = litematicabe::core::schematic;
namespace gh = litematicabe::ghost;
namespace bulk = gh::bulk;

void testJavaIntent() {
    sc::BlockRef ref;
    assert(!bulk::requestsJavaWater(ref));
    sc::PaletteEntry palette{"minecraft:oak_stairs", {{"facing", "north"}, {"waterlogged", "false"}}};
    ref.properties = &palette.properties;
    assert(!bulk::requestsJavaWater(ref));
    palette.properties[1].second = "1";
    assert(!bulk::requestsJavaWater(ref));
    palette.properties[1].second = "true";
    assert(bulk::requestsJavaWater(ref));
    assert(bulk::kSourceWater == "minecraft:water[liquid_depth=0]");
}

void testNativeLayers() {
    sc::McstructureFile file;
    file.size[0] = file.size[1] = 1;
    file.size[2] = 7;
    file.palette = {
        {"minecraft:flowing_water", "minecraft:water", {{"liquid_depth", "3"}}},
        {"minecraft:oak_stairs", "minecraft:oak_stairs", {}},
        {"minecraft:lava", "minecraft:lava", {{"liquid_depth", "0"}}},
        {"minecraft:air", "minecraft:air", {}},
    };
    file.blocks  = { 1,  3, 1,  1,  1, -1,  1};
    file.liquids = { 0,  0, 2,  3, 88, -1};
    std::vector<sc::BlockRef> cells;
    assert(sc::forEachBlock(file, [&](sc::BlockRef const& ref) { cells.push_back(ref); return true; }));
    assert(cells.size() == 6);
    assert(cells[0].name == "minecraft:oak_stairs" && cells[0].extraPaletteIndex == 0);
    auto const& flowing = file.palette[*cells[0].extraPaletteIndex];
    assert(flowing.name == "minecraft:flowing_water" && flowing.states.front().second == "3");
    assert(cells[1].name == "minecraft:water" && !cells[1].extraPaletteIndex); // 液体主层回退不变
    assert(cells[2].paletteIndex == cells[0].paletteIndex && cells[2].extraPaletteIndex == 2);
    assert(!cells[3].extraPaletteIndex && !cells[4].extraPaletteIndex && !cells[5].extraPaletteIndex);
    assert(cells[5].z == 6);
}

void testExtraFollowsCompaction() {
    std::vector<gh::PendingBlock> cells{
        {0, 0, 0, 1, 1, true}, {1, 0, 0, 2, 2, true, 7}, {-1, 0, 0, 1, 1, true},
        {0, 1, 0, 1, 1, true}, {0, -1, 0, 1, 1, true}, {0, 0, 1, 1, 1, true}, {0, 0, -1, 1, 1, true},
    };
    assert(gh::cullInterior(cells).removed == 1);
    assert(cells.front().x == 1 && cells.front().runtimeId == 2 && cells.front().extraPaletteId == 7);
}

void testReadback() {
    constexpr std::uint64_t kPrimary = 10;
    constexpr std::uint64_t kExtra = 20;
    int reads = 0;
    int writes = 0;
    std::uint64_t actualExtra = 0;
    auto const readPrimary = [] { return kPrimary; };
    auto const readExtra = [&] { ++reads; return actualExtra; };
    auto const writeExtra = [&] { ++writes; actualExtra = kExtra; return true; };
    bulk::LayerHashes const dry{kPrimary, std::nullopt};
    assert(dry.applyExtra(readExtra, writeExtra) && dry.matches(readPrimary, readExtra));
    assert(reads == 0 && writes == 0);
    bulk::LayerHashes const wet{kPrimary, kExtra};
    assert(!wet.matches(readPrimary, readExtra));
    assert(!wet.applyExtra(readExtra, [] { return false; }));
    assert(!wet.applyExtra(readExtra, [] { return true; })); // 返回成功但没落地
    assert(wet.applyExtra(readExtra, writeExtra) && wet.matches(readPrimary, readExtra));
    assert(wet.applyExtra(readExtra, writeExtra) && writes == 1); // 已正确则不重复写
    assert(!wet.matches([] { return 0; }, readExtra)); // 写附加层后主层仍须正确
}
} // namespace

int main() {
    testJavaIntent();
    testNativeLayers();
    testExtraFollowsCompaction();
    testReadback();
}
