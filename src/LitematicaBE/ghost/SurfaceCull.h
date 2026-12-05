#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace litematicabe::ghost {

// 收集阶段只保留坐标、调色板下标和遮挡标志。
struct PendingBlock {
    std::int32_t  x{};
    std::int32_t  y{};
    std::int32_t  z{};
    std::uint32_t runtimeId{};
    std::uint32_t paletteId{};
    bool occludes{};
    std::uint32_t extraPaletteId{}; // 批量放置附加层，0 = 无
    bool hidden{}; // 不发虚影，仍保留真实放置格
    std::uint32_t projectionPaletteId{};
};

struct CullStats {
    std::size_t input{};
    std::size_t kept{};
    std::size_t removed{};
};

// 去掉「6 个邻居都是不透明完整方块」的内部方块。
//
// 判定「邻居算不算遮挡」完全由 `OcclusionTable`（`occlusion.json`）决定：
// 玻璃、楼梯、半砖、栅栏、门、树叶等不完整/可透视方块**不遮挡**，它们旁边的面必须保留。
// 投影边界外视为空气，所以边界上的方块一定不会被剔除。
//
// 复杂度 O(n)，空间索引是一次性的 `unordered_map<坐标打包, 下标>`。
CullStats cullInterior(std::vector<PendingBlock>& blocks, bool keepForPlacement = false);

} // namespace litematicabe::ghost
