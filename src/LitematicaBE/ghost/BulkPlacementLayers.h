#pragma once

#include <cstdint>
#include <optional>

namespace litematicabe::ghost::bulk {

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
