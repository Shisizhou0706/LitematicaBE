// 由独立的 tools/write-check 工程调用；不链接 BDS。
#include "LitematicaBE/core/nbt/NbtWriter.h"
#include "LitematicaBE/core/schematic/McstructureFile.h"
#include "LitematicaBE/core/schematic/McstructureWriter.h"

#include <filesystem>
#include <string>
#include <utility>

namespace nb = litematicabe::core::nbt;
namespace save = litematicabe::core::save;
namespace sch = litematicabe::core::schematic;

void nativeSaveRoundTrip(std::filesystem::path const& path, void (*check)(bool, std::string const&)) {
    save::RegionScan scan;
    scan.sizeX = 2;
    scan.sizeY = 1;
    scan.sizeZ = 2;
    scan.originX = -24;
    scan.originY = 71;
    scan.originZ = 99;
    auto stair = nb::makeCompound();
    nb::put(*stair, "upside_down_bit", nb::makeByte(1));
    nb::put(*stair, "weirdo_direction", nb::makeInt(1));
    nb::put(*stair, "minecraft:corner", nb::makeString("inner_left"));
    auto water = nb::makeCompound();
    nb::put(*water, "liquid_depth", nb::makeInt(0));
    auto flowing = nb::makeCompound();
    nb::put(*flowing, "liquid_depth", nb::makeInt(5));
    auto shelf = nb::makeCompound();
    nb::put(*shelf, "direction", nb::makeInt(3));
    nb::put(*shelf, "books_stored", nb::makeInt(41));
    scan.palette = {{"minecraft:air", {}}, {"minecraft:orange_wool_stairs", stair}, {"minecraft:water", water},
                    {"minecraft:flowing_water", flowing}, {"minecraft:chiseled_bookshelf", shelf}};
    // z 最快；依次为含水楼梯、只有附加层的流水、主层流水、书架。
    scan.grid = {1, -1, 3, 4};
    scan.liquids = {2, 3, -1, -1};
    sch::McstructureWriteOptions options;
    std::string error;
    if (!sch::writeMcstructureFile(path, scan, options, error)) {
        check(false, "native liquid fixture write: " + error);
        return;
    }
    sch::McstructureFile parsed;
    auto const read = sch::readMcstructure(path, parsed);
    check(read.ok(), "native liquid fixture read: " + read.message);
    if (!read.ok()) return;
    check(parsed.palette.size() == 5 && parsed.palette[3].name == "minecraft:flowing_water",
          "native flowing_water retains exact serialized name");
    check(parsed.liquids == scan.liquids && parsed.blocks == std::vector<std::int32_t>{1, 0, 3, 4},
          "native layer indices and empty sentinel survive write and read");
    check(sch::verifyMcstructure(parsed, scan, options).empty(), "native typed snapshot round trip");
    if (parsed.palette.size() != 5 || !parsed.palette[1].typedStates || parsed.liquids.empty()) return;
    parsed.liquids[0] = -1;
    check(!sch::verifyMcstructure(parsed, scan, options).empty(), "readback rejects lost secondary water");
    parsed.liquids[0] = 2;
    nb::put(*parsed.palette[1].typedStates, "upside_down_bit", nb::makeInt(1));
    check(!sch::verifyMcstructure(parsed, scan, options).empty(), "readback rejects same text encoded as wrong NBT type");
    nb::put(*parsed.palette[1].typedStates, "upside_down_bit", nb::makeByte(1));
    parsed.origin[0] += scan.originX;
    check(!sch::verifyMcstructure(parsed, scan, options).empty(), "readback rejects a doubled absolute origin");
    scan.liquids[0] = 1000;
    check(!sch::buildMcstructure(scan, options).ok(), "native writer rejects out-of-range liquid index");
    scan.liquids.pop_back();
    check(!sch::buildMcstructure(scan, options).ok(), "native writer rejects truncated liquid layer");
    scan.liquids.clear();
    options.writeLiquidLayer = false;
    if (!sch::writeMcstructureFile(path, scan, options, error)) {
        check(false, "native no-secondary fixture write: " + error);
        return;
    }
    sch::McstructureFile singleLayer;
    check(sch::readMcstructure(path, singleLayer).ok() && singleLayer.liquids.empty()
          && sch::verifyMcstructure(singleLayer, scan, options).empty(), "explicit no-secondary option remains supported");
}
