#pragma once

#include "LitematicaBE/ghost/BlockHook.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

class Player;
class ItemStack;
class ItemStackBase;
class BlockPos;

namespace litematicabe::easyplace {

// 轻松放置由 Item::useOn 提供玩家上下文，在 setBlock 前改写目标。
// 物品扣除差异在原版物品使用事务返回时按净额修正。

bool install();
void uninstall();
[[nodiscard]] bool installed();

// 选点和轻松放置共用 Item::useOn 钩子。回调返回 true 时拦截原版交互。
using UseOnInterceptor = std::function<bool(::Player&, ::ItemStack&, ::BlockPos const&, unsigned char)>;

// 只支持一个拦截器。传入 nullptr 清除。
void setUseOnInterceptor(UseOnInterceptor fn);
[[nodiscard]] bool hasUseOnInterceptor();

// 观察回调在原版 Player::useItem 之后执行。对方块的交互走 Item::useOn。
// 回调中不能再次调用 Player::useItem。
using UseItemObserver = std::function<void(::Player&, ::ItemStackBase&)>;

void setUseItemObserver(UseItemObserver fn);
[[nodiscard]] bool hasUseItemObserver();

bool toggle(std::string const& playerName);
[[nodiscard]] bool enabledFor(std::string const& playerName);
void               clearAll();
[[nodiscard]] std::size_t enabledCount();

ghost::SetBlockVerdict filterSetBlock(
    ::BlockSource&  source,
    ::BlockPos const& pos,
    ::Block const&  incoming,
    ::Block const*& out
);

struct Stats {
    std::uint64_t useOnCalls{};       // Item::useOn 命中次数（真正承载方块放置的那条链路）
    std::uint64_t useItemCalls{};     // Player::useItem 命中次数（对空气使用物品）
    std::uint64_t candidates{};       // 落在投影格且与投影不一致
    std::uint64_t replacedSameItem{}; // 同类方块、只改状态（不需要会计）
    std::uint64_t replacedSwap{};     // 异类方块、走了背包扣料
    std::uint64_t alreadyRight{};     // 与投影一致，放行
    std::uint64_t notReplaceable{};   // 该格存在但不可替换（解析失败）
    std::uint64_t riskySkipped{};     // 手上/目标方块是多格或流体，跳过
    std::uint64_t denied{};           // 背包没有目标物品，拒绝放置
    std::uint64_t accounted{};        // 完成净额修正的次数
    std::uint64_t accountMissing{};   // 修正时目标物品不足（不守恒，已计数）
    std::uint64_t airRequests{};
    std::uint64_t airThrottled{};
    std::uint64_t airPlaced{};
    std::int64_t  airShortestGapMs{}; // 同一玩家两次成功落地的最短间隔，0 表示尚无样本。
};

[[nodiscard]] Stats stats();

[[nodiscard]] std::string describe();

} // namespace litematicabe::easyplace
