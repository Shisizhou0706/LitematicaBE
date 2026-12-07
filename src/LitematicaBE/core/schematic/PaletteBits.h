#pragma once

#include <cstddef>

namespace litematicabe::core::schematic {

// BlockStates 至少用 2 位。调色板超过 256 项用至少 9 位，超过 512 项用至少 10 位。
// 读写端必须使用同一位宽。
[[nodiscard]] inline int bitsForPalette(std::size_t paletteSize) noexcept {
    int bits = 2;
    while ((static_cast<unsigned long long>(1) << bits) < paletteSize) {
        ++bits;
    }
    if (paletteSize > 256 && bits < 9) {
        bits = 9;
    }
    if (paletteSize > 512 && bits < 10) {
        bits = 10;
    }
    return bits;
}

} // namespace litematicabe::core::schematic
