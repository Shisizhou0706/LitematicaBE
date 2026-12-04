#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace litematicabe::mapping {

// 基岩方块和状态对应的虚影排列。
struct GhostResolveResult {
    // ghost 方块 identifier（`lit:g_*`）；未命中时为映射表的 `default`。
    std::string ghost;
    // V2 规则输出且由 addon 声明的状态。
    std::vector<std::pair<std::string, std::string>> extraStates;
    // 是否命中了可用的目标虚影。
    bool matched{};
};

// 运行时读取 lit-tools mapgen-v2 生成的 ghost_map_v2.json。
class GhostMap {
public:
    static GhostMap& getInstance();

    // 从指定文件加载；失败时保留旧数据并返回 false。
    bool load(std::filesystem::path const& file);

    // 按插件目录查找 data/ghost_map_v2.json 或 ghost_map_v2.json。
    bool ensureLoaded();

    // 强制从模组目录重新加载并清空解析缓存（`/lit reload` 用）。
    bool loadFromModDir();

    [[nodiscard]] bool loaded() const noexcept { return mLoaded; }

    // 解析一个方块。线程不安全：只在主线程调用。
    GhostResolveResult resolve(
        std::string_view                                       javaName,
        std::vector<std::pair<std::string, std::string>> const& states
    );

    // 解析并直接得到 ghost 的完整状态串（`name[k=v,...]`）。
    std::string resolveStateString(
        std::string_view                                       javaName,
        std::vector<std::pair<std::string, std::string>> const& states
    );

    // 清空解析缓存（热重载映射表后调用）。
    void clearCache();

    struct Stats {
        std::size_t   blocks{};
        std::uint64_t hits{};
        std::uint64_t misses{};
        std::uint64_t cacheSize{};
    };

    [[nodiscard]] Stats stats() const;

    [[nodiscard]] std::string const& lastError() const noexcept { return mLastError; }

private:
    GhostMap() = default;

    bool        mLoaded{};
    std::string mLastError;
    std::string mDefaultGhost;

    // 用 pimpl 隔离 nlohmann::json，避免头文件把 60k 行的依赖带进到处 include 的地方。
    struct Impl;
    std::unique_ptr<Impl> mImpl;

    std::unordered_map<std::string, GhostResolveResult> mCache;
    Stats                                              mStats{};
};

} // namespace litematicabe::mapping
