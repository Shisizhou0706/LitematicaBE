#pragma once

#include "LitematicaBE/mapping/JavaBlockMap.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

class Block;

namespace litematicabe::mapping {

// 将已转换的 Bedrock 状态解析成服务器的方块排列。
class PlaceResolve {
public:
    static PlaceResolve& getInstance();

    // 精度：Exact 原样命中 / Mapped 改名后命中 / Default 只认出名字 / Failed 放不了。
    enum class Precision : std::uint8_t { Exact, Mapped, Default, Failed };

    struct Result {
        ::Block const* block{};
        Precision      precision{Precision::Failed};
        std::string    sample;        // 实际命中的 `name[states]`，诊断用
        bool           stateApplied{}; // 状态是否真的被注册表采纳（false = 退回默认状态，方向会丢）
        std::string    failure;
    };

    // @param isBedrock true 表示状态串已经是 Bedrock 口径（结构文件），不做名字/属性转换。
    Result resolve(std::string_view stateText, bool isBedrock);
    Result resolve(BedrockBlockState const& state);
    Result resolve(JavaBlockMap::Result const& state, std::string_view sourceName, bool hadSourceStates);

    // 检查 Java 映射表是否可用。
    bool ensureLoaded();

    [[nodiscard]] std::string const& lastError() const;

    // 清空解析缓存（`/lit reload` 后调用）。
    void clear();

    struct Stats {
        std::uint64_t exact{};
        std::uint64_t mapped{};
        std::uint64_t defaulted{};
        std::uint64_t failed{};
        std::uint64_t cached{};
    };

    [[nodiscard]] Stats stats() const;

    // 诊断：把状态串的候选链打印成一行，`/lit place` 出错时用。
    [[nodiscard]] std::string explain(std::string_view stateText, bool isBedrock);

private:
    PlaceResolve() = default;
    PlaceResolve(PlaceResolve const&)            = delete;
    PlaceResolve& operator=(PlaceResolve const&) = delete;


    std::unordered_map<std::string, Result> mCache;
    Stats                                   mStats{};
    Result record(Result result);
};

} // namespace litematicabe::mapping
