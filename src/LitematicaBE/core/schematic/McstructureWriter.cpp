#include "LitematicaBE/core/schematic/McstructureWriter.h"

#include "LitematicaBE/core/nbt/NbtWriter.h"
#include "LitematicaBE/core/schematic/McstructureFile.h"

#include <bit>

#include <cstdint>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace litematicabe::core::schematic {

namespace {

namespace nb    = litematicabe::core::nbt;
namespace store = litematicabe::core::save;

bool validIndices(std::vector<std::int32_t> const& layer, std::size_t paletteSize) {
    return std::ranges::all_of(layer, [paletteSize](auto index) {
        return index == -1 || (index >= 0 && static_cast<std::size_t>(index) < paletteSize);
    });
}

bool statesMatch(nb::TagPtr const& expected, nb::TagPtr const& actual) {
    if (!actual || !actual->isCompound()) return false;
    if (!expected) return actual->compound.empty();
    if (expected->compound.size() != actual->compound.size()) return false;
    for (auto const& [key, value] : expected->compound) {
        auto const* other = actual->find(key);
        if (!value || !other || value->type != other->type) return false;
        switch (value->type) {
        case nb::TagType::Byte:
        case nb::TagType::Short:
        case nb::TagType::Int:
        case nb::TagType::Long:
            if (value->intValue != other->intValue) return false;
            break;
        case nb::TagType::Float:
        case nb::TagType::Double:
            if (std::bit_cast<std::uint64_t>(value->doubleValue)
                != std::bit_cast<std::uint64_t>(other->doubleValue)) return false;
            break;
        case nb::TagType::String:
            if (value->stringValue != other->stringValue) return false;
            break;
        default:
            return false;
        }
    }
    return true;
}

} // namespace

std::string verifyMcstructure(
    McstructureFile const& file, store::RegionScan const& scan, McstructureWriteOptions const& options
) {
    if (file.origin[0] != scan.originX || file.origin[1] != scan.originY || file.origin[2] != scan.originZ
        || file.size[0] != scan.sizeX || file.size[1] != scan.sizeY || file.size[2] != scan.sizeZ) {
        return "原点或尺寸与扫描快照不符";
    }
    if (file.palette.size() != scan.palette.size()) return "调色板长度与扫描快照不符";
    for (std::size_t i = 0; i < scan.palette.size(); ++i) {
        if (file.palette[i].name != scan.palette[i].name
            || !statesMatch(scan.palette[i].typedStates, file.palette[i].typedStates)) {
            return "调色板名字、状态值或类型不符，下标 " + std::to_string(i) + "：" + scan.palette[i].name;
        }
    }
    if (file.blocks.size() != scan.grid.size()
        || file.liquids.size() != (options.writeLiquidLayer ? scan.grid.size() : 0)
        || (!scan.liquids.empty() && scan.liquids.size() != scan.grid.size())) {
        return "方块层或附加层长度与扫描快照不符";
    }
    for (std::size_t i = 0; i < scan.grid.size(); ++i) {
        if (file.blocks[i] != (scan.grid[i] < 0 ? 0 : scan.grid[i])) {
            return "主层方块与扫描快照不符，网格下标 " + std::to_string(i);
        }
        if (options.writeLiquidLayer && file.liquids[i] != (scan.liquids.empty() ? -1 : scan.liquids[i])) {
            return "附加层方块与扫描快照不符，网格下标 " + std::to_string(i);
        }
    }
    return {};
}

McstructureBuild buildMcstructure(store::RegionScan const& scan, McstructureWriteOptions const& options) {
    McstructureBuild build;

    if (scan.sizeX <= 0 || scan.sizeY <= 0 || scan.sizeZ <= 0) {
        build.error = ".mcstructure 尺寸非法";
        return build;
    }
    auto const volume = scan.volume();
    if (scan.grid.size() != static_cast<std::size_t>(volume) || scan.palette.empty()
        || (!scan.liquids.empty() && scan.liquids.size() != scan.grid.size())) {
        build.error = "扫描网格或调色板与选区尺寸不一致";
        return build;
    }
    if (!validIndices(scan.grid, scan.palette.size()) || !validIndices(scan.liquids, scan.palette.size())) {
        build.error = "结构层含非法调色板下标";
        return build;
    }

    // ── 主层：网格下标 → palette 下标（-1 表示空气，写 0 号）──
    auto layer0 = nb::makeList(nb::TagType::Int);
    layer0->list.reserve(scan.grid.size());
    for (auto const index : scan.grid) {
        layer0->list.push_back(nb::makeInt(index < 0 ? 0 : index));
    }

    auto layers = nb::makeList(nb::TagType::List);
    layers->list.push_back(std::move(layer0));

    if (options.writeLiquidLayer) {
        auto layer1 = nb::makeList(nb::TagType::Int);
        layer1->list.reserve(scan.grid.size());
        for (std::size_t i = 0; i < scan.grid.size(); ++i) {
            layer1->list.push_back(nb::makeInt(scan.liquids.empty() ? -1 : scan.liquids[i]));
        }
        layers->list.push_back(std::move(layer1));
    }

    // ── block_palette ──
    auto palette = nb::makeList(nb::TagType::Compound);
    palette->list.reserve(scan.palette.size());
    for (auto const& slot : scan.palette) {
        auto entry = nb::makeCompound();
        nb::put(*entry, "name", nb::makeString(slot.name));

        if (slot.typedStates && !slot.typedStates->isCompound()) {
            build.error = "调色板 states 必须是 Compound";
            return build;
        }
        nb::put(*entry, "states", slot.typedStates ? slot.typedStates : nb::makeCompound());
        nb::put(*entry, "version", nb::makeInt(options.blockVersion));
        palette->list.push_back(std::move(entry));
    }

    // ── block_position_data（方块实体）──
    auto positionData = nb::makeCompound();
    for (auto const& [index, tag] : scan.blockEntities) {
        if (!tag) {
            continue;
        }
        auto holder = nb::makeCompound();
        nb::put(*holder, "block_entity_data", tag);
        nb::put(*positionData, std::to_string(index), std::move(holder));
        ++build.entityBlocks;
    }

    auto paletteDefault = nb::makeCompound();
    nb::put(*paletteDefault, "block_palette", std::move(palette));
    nb::put(*paletteDefault, "block_position_data", std::move(positionData));

    auto paletteRoot = nb::makeCompound();
    nb::put(*paletteRoot, "default", std::move(paletteDefault));

    auto structure = nb::makeCompound();
    nb::put(*structure, "block_indices", std::move(layers));
    nb::put(*structure, "entities", nb::makeList(nb::TagType::Compound));
    nb::put(*structure, "palette", std::move(paletteRoot));

    auto size = nb::makeList(nb::TagType::Int);
    size->list.push_back(nb::makeInt(scan.sizeX));
    size->list.push_back(nb::makeInt(scan.sizeY));
    size->list.push_back(nb::makeInt(scan.sizeZ));

    auto origin = nb::makeList(nb::TagType::Int);
    origin->list.push_back(nb::makeInt(scan.originX));
    origin->list.push_back(nb::makeInt(scan.originY));
    origin->list.push_back(nb::makeInt(scan.originZ));

    auto root = nb::makeCompound();
    nb::put(*root, "format_version", nb::makeInt(options.formatVersion));
    nb::put(*root, "size", std::move(size));
    nb::put(*root, "structure", std::move(structure));
    nb::put(*root, "structure_world_origin", std::move(origin));

    build.bytes = nb::serialize(*root, nb::Endian::Little);
    if (build.bytes.empty()) {
        build.error = "NBT 序列化失败（结构不合法）";
        return build;
    }
    build.paletteSize = scan.palette.size();
    return build;
}

bool writeMcstructureFile(
    std::filesystem::path const&   file,
    store::RegionScan const&       scan,
    McstructureWriteOptions const& options,
    std::string&                   error,
    std::size_t*                   bytesOut,
    std::size_t*                   paletteOut,
    std::size_t*                   entityOut
) {
    auto const build = buildMcstructure(scan, options);
    if (!build.ok()) {
        error = build.error;
        return false;
    }
    if (!nb::writeFile(file, build.bytes, error)) {
        return false;
    }
    if (bytesOut != nullptr) {
        *bytesOut = build.bytes.size();
    }
    if (paletteOut != nullptr) {
        *paletteOut = build.paletteSize;
    }
    if (entityOut != nullptr) {
        *entityOut = build.entityBlocks;
    }
    return true;
}

} // namespace litematicabe::core::schematic
