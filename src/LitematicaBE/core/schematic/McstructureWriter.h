#pragma once

#include "LitematicaBE/core/nbt/NbtTag.h"
#include "LitematicaBE/core/save/RegionScan.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace litematicabe::core::schematic {

struct McstructureWriteOptions {
    std::int64_t blockVersion{18168865}; // block_palette[*].version（实测样本值）
    std::int64_t formatVersion{1};       // 根上的 format_version
    bool         writeLiquidLayer{true}; // 是否保留附加层（无内容时整层 -1）
};

struct McstructureBuild {
    std::vector<std::uint8_t> bytes;
    std::size_t               paletteSize{};
    std::size_t               entityBlocks{};
    std::string               error;

    [[nodiscard]] bool ok() const { return error.empty(); }
};

// Z 变化最快，调色板第零项为空气。写入时保留原始 NBT 状态类型。
McstructureBuild buildMcstructure(core::save::RegionScan const& scan, McstructureWriteOptions const& options);

struct McstructureFile;
// 按原始快照比对，返回第一处差异。
std::string verifyMcstructure(
    McstructureFile const& file,
    core::save::RegionScan const& scan,
    McstructureWriteOptions const& options
);

bool writeMcstructureFile(
    std::filesystem::path const&        file,
    core::save::RegionScan const&       scan,
    McstructureWriteOptions const&      options,
    std::string&                        error,
    std::size_t*                        bytesOut = nullptr,
    std::size_t*                        paletteOut = nullptr,
    std::size_t*                        entityOut = nullptr
);

} // namespace litematicabe::core::schematic
