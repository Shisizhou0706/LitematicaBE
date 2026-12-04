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

// 一条基岩方块状态：键 + 文本值 + NBT 类型。
// `.mcstructure` 的 `states` 值带类型（`upside_down_bit` 是 Byte、`facing_direction` 是 Int、`minecraft:cardinal_direction` 是 String）。
struct StateValue {
    std::string  key;
    std::string  value;
    std::uint8_t tagType{3}; // `nbt::TagType`：1=Byte 3=Int 8=String
};

// 调色板条目：方块名 + 状态集合。
struct PaletteSlot {
    std::string             name;
    nbt::TagPtr typedStates; // 直接从 mSerializationId 拷贝的原始状态树；空指针表示无状态
};

// 扫描统计（命令回显与排查用）。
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

// 一次选区扫描的结果。
// 内存形态刻意做成「调色板 + 满网格 int32」，而不是每格一个结构体：
// 一百万格的选区按结构体存要上百 MB，按网格只有 4 MB，而且两种格式都能直接从这里取数。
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
    // 方块实体（箱子/告示牌等内容）：网格下标 → NBT 子树。
    std::vector<std::pair<std::uint64_t, nbt::TagPtr>> blockEntities;

    ScanStats stats;

    [[nodiscard]] std::uint64_t volume() const noexcept {
        return static_cast<std::uint64_t>(sizeX) * static_cast<std::uint64_t>(sizeY)
             * static_cast<std::uint64_t>(sizeZ);
    }

    // `.mcstructure` 的线性下标：`x·sizeZ·sizeY + y·sizeZ + z`（z 最快）。
    [[nodiscard]] std::uint64_t gridIndex(std::int32_t x, std::int32_t y, std::int32_t z) const noexcept {
        return static_cast<std::uint64_t>(x) * static_cast<std::uint64_t>(sizeY)
                 * static_cast<std::uint64_t>(sizeZ)
             + static_cast<std::uint64_t>(y) * static_cast<std::uint64_t>(sizeZ)
             + static_cast<std::uint64_t>(z);
    }

    // 世界坐标 → 网格下标（越界返回 false）。
    [[nodiscard]] bool indexOf(std::int32_t wx, std::int32_t wy, std::int32_t wz, std::uint64_t& out) const;
};

struct ScanOptions {
    bool        includeBlockEntities{true};
    bool        includeLiquidLayer{false};
    std::size_t maxBlocks{0}; // 0 = 不限（调用方已按体积上限检查过）
};

// 扫描一个选区。
// 前置：区块会被主动拉起（BDS 对未加载区块的读会给出空气，导出就缺洞）。
// 线程：只在服务端主线程调用（`getBlock` / `getBlockEntity` 都不线程安全）。
bool scanRegion(::BlockSource& source, selection::Box const& box, ScanOptions const& options, RegionScan& out);

// 从实际排列的 mSerializationId 读取原始名字与完整带类型状态；失败时不猜默认态。
bool captureBlockState(::Block const& block, PaletteSlot& out);
// 仅 Java 转换与 savediag 使用文本；原生 writer 直接使用 typedStates。
std::vector<StateValue> stateValues(PaletteSlot const& slot);

} // namespace litematicabe::core::save
