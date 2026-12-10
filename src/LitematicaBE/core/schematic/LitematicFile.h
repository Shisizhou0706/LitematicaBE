#pragma once

#include <cstdint>
#include <optional>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace litematicabe::core::schematic {

// 调色板属性统一为字符串，供映射表匹配。
struct PaletteEntry {
    std::string                                     name;
    std::vector<std::pair<std::string, std::string>> properties;
};

struct Region {
    std::string  name;
    std::int32_t position[3]{};
    std::int32_t size[3]{};
    std::vector<PaletteEntry> palette;
    std::vector<std::uint64_t> states; // BlockStates 的 long 数组（当无符号读）
};

// 方块引用仅在遍历回调期间有效。
struct BlockRef {
    std::int32_t                                    x{};
    std::int32_t                                    y{};
    std::int32_t                                    z{};
    std::string_view                                name;
    std::vector<std::pair<std::string, std::string>> const* properties{};
    std::size_t                                     paletteIndex{};
    std::optional<std::size_t>                      extraPaletteIndex; // 仅 mcstructure 主层与附加层同时存在
};

struct LitematicFile {
    std::string  name;
    std::string  author;
    std::string  description;
    std::int32_t enclosingSize[3]{};
    std::int64_t version{};
    std::int64_t dataVersion{};
    std::int64_t totalBlocks{}; // 文件元数据里声明的非空气方块数（文件不可信时只作参考）
    std::vector<Region> regions;
};

struct ReadError {
    std::string message;
    [[nodiscard]] bool ok() const { return message.empty(); }
};

// 读取 gzip 压缩的大端 NBT。
ReadError readLitematic(std::filesystem::path const& file, LitematicFile& out);

// 遍历顺序为 Y、Z、X。结构非法时返回 false。
bool forEachBlock(Region const& region, std::function<bool(BlockRef const&)> const& visit);

[[nodiscard]] bool isAirOrVoid(std::string_view name) noexcept;

} // namespace litematicabe::core::schematic
