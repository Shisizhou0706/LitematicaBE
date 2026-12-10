#pragma once

#include "LitematicaBE/core/nbt/NbtTag.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace litematicabe::core::schematic {

struct JavaPaletteSlot {
    std::string                                      name; // minecraft:oak_stairs
    std::vector<std::pair<std::string, std::string>> properties;
};

// 这里接收已转换的 Java 调色板，基岩状态转换由 BedrockToJava 负责。
struct JavaRegion {
    std::int32_t sizeX{};
    std::int32_t sizeY{};
    std::int32_t sizeZ{};
    // 调色板第零项为空气。
    std::vector<JavaPaletteSlot> palette;
    // 网格按 X、Y、Z 排列，-1 表示空气。
    std::vector<std::int32_t> grid;
    std::uint64_t             totalBlocks{};

    [[nodiscard]] std::uint64_t volume() const noexcept {
        return static_cast<std::uint64_t>(sizeX) * static_cast<std::uint64_t>(sizeY)
             * static_cast<std::uint64_t>(sizeZ);
    }
};

struct LitematicWriteOptions {
    std::string  name;
    std::string  author;
    std::string  description;
    std::string  regionName;
    std::int64_t dataVersion{3953}; // MinecraftDataVersion（旧项目实测 Litematica 可读）
    std::int64_t version{7};
    std::int64_t subVersion{1};
};

struct LitematicBuild {
    std::vector<std::uint8_t> bytes; // 已 gzip（.litematic 就是 gzip 后的大端 NBT）
    std::size_t               paletteSize{};
    int                       bitsPerBlock{};
    std::string               error;

    [[nodiscard]] bool ok() const { return error.empty(); }
};

LitematicBuild buildLitematic(JavaRegion const& region, LitematicWriteOptions const& options);

bool writeLitematicFile(
    std::filesystem::path const&    file,
    JavaRegion const&               region,
    LitematicWriteOptions const&    options,
    std::string&                    error,
    std::size_t*                    bytesOut = nullptr,
    std::size_t*                    paletteOut = nullptr
);

} // namespace litematicabe::core::schematic
