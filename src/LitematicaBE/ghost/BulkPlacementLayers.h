#pragma once

#include "LitematicaBE/core/schematic/LitematicFile.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>

namespace litematicabe::ghost::bulk {

inline constexpr std::string_view kSourceWater = "minecraft:water[liquid_depth=0]";

// Java 的含水要求独立于主层映射；只认文件显式的 waterlogged=true。
inline bool requestsJavaWater(core::schematic::BlockRef const& ref) {
    return ref.properties && std::any_of(ref.properties->begin(), ref.properties->end(), [](auto const& state) {
        return state.first == "waterlogged" && state.second == "true";
    });
}

struct LayerHashes {
    std::uint64_t primary{};
    std::optional<std::uint64_t> extra;

    template <typename ReadPrimary, typename ReadExtra>
    bool matches(ReadPrimary readPrimary, ReadExtra readExtra) const {
        return readPrimary() == primary && (!extra || readExtra() == *extra);
    }

    // 调用者已完成主层写入并回读。没有附加层要求时不查询也不修改它。
    template <typename ReadExtra, typename WriteExtra>
    bool applyExtra(ReadExtra readExtra, WriteExtra writeExtra) const {
        return !extra || readExtra() == *extra || (writeExtra() && readExtra() == *extra);
    }
};

} // namespace litematicabe::ghost::bulk
