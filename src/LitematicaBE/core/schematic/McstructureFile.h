#pragma once

#include "LitematicaBE/core/nbt/NbtTag.h"
#include "LitematicaBE/core/schematic/LitematicFile.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace litematicabe::core::schematic {

// mcstructure 使用小端 NBT，兼容 gzip 和 structure 内层压缩。
// 附加层在主层为空时作为主层使用。原始状态键不去掉命名空间。
struct McstructureFile {
    struct PaletteEntry {
        std::string                                     name;      // 原始名字（如 minecraft:flowing_water）
        std::string                                     renderName; // 归一化名字（flowing_water → water）
        std::vector<std::pair<std::string, std::string>> states;     // 投影使用的文本值，键保留命名空间
        nbt::TagPtr typedStates; // 回读自检用；保留原始 NBT 类型和值
    };

    std::int32_t                size[3]{};      // x, y, z
    std::int32_t                origin[3]{};    // structure_world_origin（可选）
    std::int64_t                formatVersion{};
    std::int64_t                dataVersion{};  // palette 里第一个条目的 version
    std::vector<PaletteEntry>   palette;
    std::vector<std::int32_t>   blocks;         // layer 0
    std::vector<std::int32_t>   liquids;        // layer 1（可能为空）
    std::size_t                 blockEntityData{}; // block_position_data 条目数
    std::size_t                 entityCount{};
    std::string                 container;      // 命中的容器变体（空=原生；structure=ByteArray=内层压缩）
};

ReadError readMcstructure(std::filesystem::path const& file, McstructureFile& out);

// 方块索引按 X、Y、Z 排列，Z 变化最快。
bool forEachBlock(McstructureFile const& file, std::function<bool(BlockRef const&)> const& visit);

} // namespace litematicabe::core::schematic
