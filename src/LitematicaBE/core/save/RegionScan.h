#pragma once

#include "LitematicaBE/core/nbt/NbtTag.h"
#include "LitematicaBE/selection/SelectionStore.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

class Block;
class BlockSource;

namespace litematicabe::core::save {

// 原生导出需要保留状态值的 NBT 类型。
struct StateValue {
    std::string  key;
    std::string  value;
    std::uint8_t tagType{3}; // nbt::TagType：1=Byte 3=Int 8=String
};

struct PaletteSlot {
    std::string             name;
    nbt::TagPtr typedStates; // 直接从 mSerializationId 拷贝的原始状态树；空指针表示无状态
};

struct ScanStats {
    std::uint64_t scanned{};
    std::uint64_t nonAir{};
    std::uint64_t entities{};
    std::uint64_t liquidCells{};
    std::size_t   paletteSize{};
    std::size_t   loadedChunks{};
    std::size_t   failedChunks{};
    std::string              error;
};

// 用调色板和整数网格存储选区，避免逐格复制状态。
struct RegionScan {
    std::int32_t sizeX{};
    std::int32_t sizeY{};
    std::int32_t sizeZ{};
    std::int32_t originX{};
    std::int32_t originY{};
    std::int32_t originZ{};
    std::int32_t dimid{};

    std::vector<PaletteSlot> palette; // 0 号固定是 minecraft:air
    std::vector<std::int32_t> grid;   // 主层调色板下标；-1 = 空气/结构空
    std::vector<std::int32_t> liquids; // 附加层调色板下标；-1 = 无，空数组 = 未扫描
    std::vector<std::pair<std::uint64_t, nbt::TagPtr>> blockEntities;

    ScanStats stats;

    [[nodiscard]] std::uint64_t volume() const noexcept {
        return static_cast<std::uint64_t>(sizeX) * static_cast<std::uint64_t>(sizeY)
             * static_cast<std::uint64_t>(sizeZ);
    }

    // 线性下标按 X、Y、Z 排列，Z 变化最快。
    [[nodiscard]] std::uint64_t gridIndex(std::int32_t x, std::int32_t y, std::int32_t z) const noexcept {
        return static_cast<std::uint64_t>(x) * static_cast<std::uint64_t>(sizeY)
                 * static_cast<std::uint64_t>(sizeZ)
             + static_cast<std::uint64_t>(y) * static_cast<std::uint64_t>(sizeZ)
             + static_cast<std::uint64_t>(z);
    }

    [[nodiscard]] bool indexOf(std::int32_t wx, std::int32_t wy, std::int32_t wz, std::uint64_t& out) const;
};

struct ScanOptions {
    bool        includeBlockEntities{true};
    bool        includeLiquidLayer{false};
    std::size_t maxBlocks{0}; // 0 = 不限（调用方已按体积上限检查过）
};

// 在服务端线程扫描。未加载区块可能被 BDS 当作空气读取。
bool scanRegion(::BlockSource& source, selection::Box const& box, ScanOptions const& options, RegionScan& out);

// 读取实际排列的原始名称和带类型状态。失败时不使用默认排列。
bool captureBlockState(::Block const& block, PaletteSlot& out);
// 文本值仅用于 Java 转换和诊断，原生写入直接使用 typedStates。
std::vector<StateValue> stateValues(PaletteSlot const& slot);

} // namespace litematicabe::core::save
