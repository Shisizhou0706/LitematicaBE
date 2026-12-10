#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace litematicabe::mapping {

// 保留原始 NBT 类型，且不依赖保存模块。
struct BedrockState {
    std::string  key;
    std::string  value;
    std::uint8_t tagType{3};
};

using JavaStatePairs = std::vector<std::pair<std::string, std::string>>;

struct JavaBlock {
    std::string    name; // minecraft:oak_stairs
    JavaStatePairs properties;
};

struct ConvertStats {
    std::uint64_t names{};
    std::uint64_t renamed{};
    std::uint64_t sameName{};
    std::uint64_t droppedKeys{};
    std::uint64_t fallbackValues{};
    std::vector<std::string> samples;
};

// 缺少 export_map.json 时仍使用内置转换规则。无法转换的状态键会被丢弃并计数。
class BedrockToJava {
public:
    static BedrockToJava& getInstance();

    bool load(std::filesystem::path const& file);
    bool loadFromModDir();

    [[nodiscard]] bool               loaded() const noexcept { return mLoaded; }
    [[nodiscard]] std::string const& lastError() const noexcept { return mLastError; }

    JavaBlock convert(std::string const& bedrockName, std::vector<BedrockState> const& states);

    [[nodiscard]] ConvertStats const& stats() const noexcept { return mStats; }
    void                              resetStats();
    void                              clearCache();

    struct TableStats {
        std::size_t names{};
        std::size_t stateMaps{};
    };
    [[nodiscard]] TableStats table() const;

private:
    BedrockToJava();
    ~BedrockToJava();

    struct Impl;
    std::unique_ptr<Impl> mImpl;

    struct CacheEntry {
        JavaBlock block;
        bool      renamed{};
    };

    bool        mLoaded{};
    std::string mLastError;

    ConvertStats                               mStats{};
    std::unordered_map<std::string, CacheEntry> mCache;

    void reportSample(std::string text);
};

} // namespace litematicabe::mapping
