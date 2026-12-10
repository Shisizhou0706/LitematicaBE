#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace litematicabe::core::schematic {

// 透明名单优先匹配，其次使用名称模式，最后使用默认遮挡值。
class OcclusionTable {
public:
    static OcclusionTable& getInstance();

    bool ensureLoaded();
    bool load(std::filesystem::path const& file);

    bool occludes(std::string_view javaName);

    [[nodiscard]] bool loaded() const noexcept { return mLoaded; }
    [[nodiscard]] std::string const& lastError() const noexcept { return mLastError; }
    [[nodiscard]] std::size_t transparentCount() const noexcept { return mTransparent.size(); }

    struct Stats {
        std::uint64_t queries{};
        std::uint64_t occluders{};
        std::uint64_t transparent{};
        std::size_t   cacheSize{};
    };

    [[nodiscard]] Stats stats() const;

private:
    OcclusionTable() = default;

    bool        mLoaded{};
    bool        mDefaultOccludes{true};
    std::string mLastError;

    std::unordered_set<std::string>              mTransparent;
    std::vector<std::string>                     mSuffixes;
    std::vector<std::string>                     mContains;
    std::unordered_map<std::string, bool>        mCache;
    mutable Stats                                mStats{};
};

} // namespace litematicabe::core::schematic
