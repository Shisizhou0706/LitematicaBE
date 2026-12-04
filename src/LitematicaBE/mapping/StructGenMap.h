#pragma once

#include "LitematicaBE/mapping/BlockStateText.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace litematicabe::mapping {

// 活塞族（不带 `minecraft:` 前缀）。这三个方块的映射在 piston-test 构建里走 StructGen 新表。
[[nodiscard]] inline bool isPistonFamilyName(std::string_view bareName) {
    return bareName == "piston" || bareName == "sticky_piston" || bareName == "piston_head";
}

// 真实放置与投影共用 Java→Bedrock 的名字和状态转换；不查询 BDS 注册表。
// 真实放置在 PlaceResolve 验证注册表结果。Filtered/Dropped 表示主动跳过，不是查表失败。
// `LITEMATICABE_WITH_STRUCTGEN` 及旧 `LITEMATICABE_PISTON_AB` 构建可读
// `<插件目录>/data/structgen/blockmap`；未编入或数据不可用时 map() 返回 nullopt。
class StructGenMap {
public:
    enum class Kind { Mapped, Filtered, Dropped, Unmapped };

    struct Result {
        Kind        kind{Kind::Unmapped};
        std::string name;   //< 去掉 `minecraft:` 的 Bedrock 名；非 Mapped 时为空
        StatePairs  states; //< Bedrock 状态（已按 key 排序）
    };

    static StructGenMap& getInstance();

    // 首次调用时从插件目录显式加载；失败后所有 map() 返回 nullopt。
    bool ensureLoaded();

    [[nodiscard]] bool              loaded() const noexcept { return mReady; }
    [[nodiscard]] std::string const& lastError() const noexcept { return mError; }

    // @param javaStateText 完整 Java 状态串（`minecraft:piston[facing=north,extended=true]`）
    [[nodiscard]] std::optional<Result> map(std::string_view javaStateText);

    [[nodiscard]] std::size_t nameCount() const noexcept;
    [[nodiscard]] std::size_t familyCount() const noexcept;
    [[nodiscard]] std::size_t ruleCount() const noexcept;

private:
    StructGenMap();
    ~StructGenMap();
    StructGenMap(StructGenMap const&)            = delete;
    StructGenMap& operator=(StructGenMap const&) = delete;

    struct Impl;
    std::unique_ptr<Impl> mImpl;

    bool        mTried{};
    bool        mReady{};
    std::string mError;
};

} // namespace litematicabe::mapping
