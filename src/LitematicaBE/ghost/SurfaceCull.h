#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace litematicabe::ghost {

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

// 仅剔除六个相邻格都遮挡的内部方块。投影边界外视为空气。
CullStats cullInterior(std::vector<PendingBlock>& blocks, bool keepForPlacement = false);

} // namespace litematicabe::ghost
