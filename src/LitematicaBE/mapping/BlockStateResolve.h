#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace litematicabe::mapping {

// 状态值按布尔、整数、浮点数、字符串的顺序解析，与 HologramLib 一致。
class BlockStateResolve {
public:
    static BlockStateResolve& getInstance();

    bool resolve(std::string_view stateText, std::uint32_t& outId);

    [[nodiscard]] static std::string_view nameOf(std::string_view stateText) noexcept;

    void clear();

    struct Stats {
        std::uint64_t hits{};
        std::uint64_t misses{};
        std::uint64_t failures{};
        std::size_t   cached{};
    };

    [[nodiscard]] Stats stats() const;

private:
    BlockStateResolve() = default;

    std::unordered_map<std::string, std::uint32_t> mCache;
    Stats                                          mStats{};
};

} // namespace litematicabe::mapping
