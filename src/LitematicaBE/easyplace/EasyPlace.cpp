#include "LitematicaBE/easyplace/EasyPlace.h"
#include "LitematicaBE/core/place/PlaceGuard.h"
#include "LitematicaBE/ghost/BlockHook.h"
#include "LitematicaBE/ghost/ProjectionManager.h"

#include "ll/api/memory/Hook.h"

#include "mc/world/actor/Actor.h"
#include "mc/world/actor/player/Inventory.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/gamemode/InteractionResult.h"
#include "mc/world/inventory/transaction/InventoryTransactionError.h"
#include "mc/world/inventory/transaction/ItemUseInventoryTransaction.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/ItemUseMethod.h"
#include "mc/world/item/ItemUsedOnEventContext.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/GameType.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockType.h"

#include <gsl/util>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace litematicabe::easyplace {

namespace {

namespace place = litematicabe::core::place;

// 开关按玩家名存：命令层拿到的只有名字，会话对象随时可能重生/换维度。
std::unordered_set<std::string> gEnabled;

Stats sStats{};

// 放置上下文

// 一次 Item::useOn / Player::useItem 内的统计（同一次放置可能写多格）。
struct PlacedPair {
    ::BlockPos anchor;
    ::BlockPos other;
    ::Block const* anchorTarget;
    ::Block const* otherTarget;
};

struct Context {
    ::Player* player{};
    int       slot{};
    bool      mainHand{};
    // 本次真正落下了真方块的格。
    std::vector<::BlockPos> filled;
    std::optional<PlacedPair> pair;
};

thread_local Context tCtx{};

// 生命周期和原版物品使用事务一致，离开 handle 前完成净额修正。
struct PlacementTransaction {
    ::Player& player;
    int slot;
    std::optional<::ItemStack> handBefore;
    std::unordered_map<::BlockType const*, int> materials;
};

thread_local PlacementTransaction* tPlacement = nullptr;
std::unordered_map<std::string, std::int64_t> gLastNoticeMs;

std::int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()
    )
        .count();
}

void notifyMissing(::Player& player, ::BlockType const& target) {
    auto const now  = nowMs();
    auto&      last = gLastNoticeMs[player.getRealName()];
    if (now - last < 1500) {
        return;
    }
    last = now;
    player.sendMessage("§e[投影] 背包和潜影盒里都没有 §f" + target.getTypeName() + "§e，已阻止这次放置§r");
}

// 放置成功后立即按当前库存扣料。手持槽只补回原版实际扣除的数量。
void settlePlacement(PlacementTransaction& transaction) {
    if (transaction.materials.empty()) return;

    auto& player = transaction.player;
    auto& inv = player.getInventory();
    int consumed = 0;
    bool complete = true;
    for (auto const& [type, amount] : transaction.materials) {
        int const taken = place::takeBlockItem(inv, *type, amount, transaction.slot);
        consumed += taken;
        complete &= taken == amount;
    }

    auto& original = *transaction.handBefore;
    if (transaction.slot < inv.getContainerSize()) {
        auto const& current = inv.getItem(transaction.slot);
        if (current.isNull() || (current.matchesItem(original) && current.hasSameUserData(original))) {
            int const currentCount = current.isNull() ? 0 : static_cast<int>(current.mCount);
            int const refund = std::min(consumed, static_cast<int>(original.mCount) - currentCount);
            if (refund > 0) {
                original.set(currentCount + refund);
                inv.setItem(transaction.slot, original);
            }
        }
    }

    if (complete) ++sStats.accounted;
    else ++sStats.accountMissing;
    player.sendInventory(false);
}

void replacementApplied(::BlockPos const& pos, ::Block const& incoming, ::Block const& target) {
    auto& context = tCtx;
    auto* transaction = tPlacement;
    if (!transaction || context.player != &transaction->player || !context.mainHand
        || !transaction->handBefore || context.slot != transaction->slot
        || context.player->getPlayerGameType() == ::GameType::Creative
        || &incoming.getBlockType() == &target.getBlockType()) {
        return;
    }

    ++transaction->materials[&target.getBlockType()];
    context.filled.push_back(pos);
    ++sStats.replacedSwap;
}

void flushContext() {
    if (tCtx.player != nullptr) {
        if (auto const& pair = tCtx.pair) {
            auto& source = tCtx.player->getDimensionBlockSource();
            if (source.getBlock(pair->anchor) == *pair->anchorTarget
                && source.getBlock(pair->other) == *pair->otherTarget) {
                tCtx.filled.push_back(pair->anchor);
                tCtx.filled.push_back(pair->other);
            }
        }
        for (auto const& cell : tCtx.filled) {
            ghost::ProjectionManager::getInstance().onCellFilled(cell.x, cell.y, cell.z, *tCtx.player);
        }
    }
    tCtx = Context{};
}

// setBlock 过滤

} // namespace

ghost::SetBlockVerdict
filterSetBlock(::BlockSource& source, ::BlockPos const& pos, ::Block const& incoming, ::Block const*& out) {
    out = nullptr;
    (void)source;

    auto& ctx = tCtx;
    if (ctx.player == nullptr) {
        return ghost::SetBlockVerdict::Pass; // 不是玩家放置
    }
    if (incoming.isAir()) {
        return ghost::SetBlockVerdict::Pass; // 挖掘/其他写空气
    }

    ::Block const* target = nullptr;
    if (!ghost::ProjectionManager::getInstance().targetBlockAt(pos.x, pos.y, pos.z, target)) {
        return ghost::SetBlockVerdict::Pass; // 不在任何投影里
    }
    if (target == nullptr) {
        ++sStats.notReplaceable;
        return ghost::SetBlockVerdict::Pass;
    }
    auto const part = place::pairPart(*target);
    auto const incomingPart = place::pairPart(incoming);
    if (part || incomingPart) {
        // 原版物品负责生成两格并扣一份材料。只改写占用同样两格的同类物品。
        if (part != incomingPart || &incoming.getBlockType() != &target->getBlockType()) {
            return ghost::SetBlockVerdict::Pass;
        }
        int const sign = part->secondary ? -1 : 1;
        ::BlockPos const partnerPos{pos.x + sign * part->dx, pos.y + sign * part->dy, pos.z + sign * part->dz};
        ::Block const* partner = nullptr;
        auto expected = *part;
        expected.secondary = !part->secondary;
        if (!ghost::ProjectionManager::getInstance().targetBlockAt(partnerPos.x, partnerPos.y, partnerPos.z, partner)
            || !partner || &partner->getBlockType() != &target->getBlockType() || place::pairPart(*partner) != expected) {
            return ghost::SetBlockVerdict::Pass;
        }
        ctx.pair = part->secondary ? PlacedPair{partnerPos, pos, partner, target}
                                   : PlacedPair{pos, partnerPos, target, partner};
        if (target->mSerializationIdHash == incoming.mSerializationIdHash) {
            ++sStats.alreadyRight;
            return ghost::SetBlockVerdict::Pass;
        }
        if (!enabledFor(ctx.player->getRealName())) return ghost::SetBlockVerdict::Pass;
        ++sStats.candidates;
        ++sStats.replacedSameItem;
        out = target;
        return ghost::SetBlockVerdict::Replace;
    }
    if (target->mSerializationIdHash == incoming.mSerializationIdHash) {
        ++sStats.alreadyRight;
        // 玩家自己放对了：这一格从此是真方块，ghost 不该再盖它。
        ctx.filled.push_back(pos);
        return ghost::SetBlockVerdict::Pass;
    }

    ::BlockType const* incomingType = &incoming.getBlockType();
    ::BlockType const* targetType   = &target->getBlockType();

    // 开关只控制改写，不控制已填充登记：
    // 没开轻松放置的玩家照样会在这个格子上放下真方块，ghost 层同样不该再盖住它。
    if (!enabledFor(ctx.player->getRealName())) {
        ctx.filled.push_back(pos);
        return ghost::SetBlockVerdict::Pass;
    }

    if (place::isFluidType(*incomingType) || place::isFluidType(*targetType)) {
        ++sStats.riskySkipped;
        // 放行意味着这一格会变成玩家放的方块，服务端已经有真方块了，同样不能再拿 ghost 盖。
        ctx.filled.push_back(pos);
        return ghost::SetBlockVerdict::Pass;
    }

    ::Player& player = *ctx.player;
    bool const creative = player.getPlayerGameType() == ::GameType::Creative;

    ++sStats.candidates;
    if (creative) {
        out = target;
        ctx.filled.push_back(pos);
        ++sStats.replacedSameItem; // 创造模式不扣物品，按“无需会计”计数
        return ghost::SetBlockVerdict::Replace;
    }

    // 同一方块类型、只是状态不同（楼梯朝向/台阶上下半…）：引擎扣的就是同一个物品，
    // 直接改状态即可，不需要任何会计。
    if (incomingType == targetType) {
        out = target;
        ctx.filled.push_back(pos);
        ++sStats.replacedSameItem;
        return ghost::SetBlockVerdict::Replace;
    }

    // 换料需要原版物品事务提供明确的结算边界。
    auto* transaction = tPlacement;
    auto& inv = player.getInventory();
    if (!transaction || &transaction->player != &player || !ctx.mainHand || ctx.slot != transaction->slot
        || ctx.slot < 0 || ctx.slot >= inv.getContainerSize() || inv.getItem(ctx.slot).isNull()) {
        ctx.filled.push_back(pos);
        return ghost::SetBlockVerdict::Pass;
    }
    auto const used = transaction->materials.find(targetType);
    bool const available = used == transaction->materials.end()
        ? place::hasBlockItem(inv, *targetType, ctx.slot)
        : place::countBlockItem(inv, *targetType, ctx.slot) > used->second;
    if (!available) {
        notifyMissing(player, *targetType);
        ++sStats.denied;
        return ghost::SetBlockVerdict::Deny;
    }

    if (!transaction->handBefore) transaction->handBefore.emplace(inv.getItem(ctx.slot));
    out = target;
    return ghost::SetBlockVerdict::Replace;
}

namespace {

LL_TYPE_INSTANCE_HOOK(
    ItemUseTransactionHook,
    ll::memory::HookPriority::Highest,
    ::ItemUseInventoryTransaction,
    &::ItemUseInventoryTransaction::$handle,
    ::InventoryTransactionError,
    ::Player& player,
    bool isSenderAuthority
) {
    if (this->mActionType != ::ItemUseInventoryTransaction::ActionType::Place || !enabledFor(player.getRealName())) {
        return origin(player, isSenderAuthority);
    }

    PlacementTransaction transaction{player, this->mSlot};
    auto const result = [&] {
        auto restorePlacement = gsl::finally([previous = std::exchange(tPlacement, &transaction)] {
            tPlacement = previous;
        });
        return origin(player, isSenderAuthority);
    }();
    auto restorePlacement = gsl::finally([previous = std::exchange(tPlacement, nullptr)] {
        tPlacement = previous;
    });
    settlePlacement(transaction);
    return result;
}

// “使用物品”的观察回调（木剑开面板）。只读，不参与任何拦截判定。
// 定义必须早于 PlayerUseItemHook（宏展开后函数体直接引用它）。
UseItemObserver gUseItemObserver;

// Player::useItem 覆盖“对空气使用物品”（吃/喝/扔），是附带上下文；方块放置真正走 Item::useOn（见下）。
LL_TYPE_INSTANCE_HOOK(
    PlayerUseItemHook,
    ll::memory::HookPriority::Highest,
    ::Player,
    &::Player::$useItem,
    void,
    ::ItemStackBase& instance,
    ::ItemUseMethod  method,
    bool             consume
) {
    ++sStats.useItemCalls;

    // 嵌套调用（引擎内部再进 useItem）时先存旧上下文，出栈再恢复。
    Context const saved = tCtx;

    auto* player = thisFor<::Player>();
    tCtx         = Context{};
    tCtx.player = player;

    origin(instance, method, consume);

    // 观察者（木剑开面板）：只读，放在原逻辑之后，绝不影响物品消耗与放置会计。
    if (player != nullptr) {
        if (auto const& observer = gUseItemObserver; observer != nullptr) {
            observer(*player, instance);
        }
    }

    flushContext();
    tCtx = saved;
}

ll::memory::HookRegistrar<PlayerUseItemHook> gUseItemHook;

// 「放置之前」的拦截回调（木剑选点）。只在服务端主线程读写，不加锁。
UseOnInterceptor gInterceptor;

// 右键方块经过 Item::useOn，这里记录玩家供 setBlock 过滤器使用。
LL_TYPE_INSTANCE_HOOK(
    ItemUseOnHook,
    ll::memory::HookPriority::Highest,
    ::Item,
    &::Item::useOn,
    ::InteractionResult,
    ::ItemStack&             item,
    ::Actor&                 entity,
    int                      x,
    int                      y,
    int                      z,
    uchar                    face,
    ::Vec3 const&            clickPos,
    ::ItemUsedOnEventContext ctx
) {
    ++sStats.useOnCalls;

    // 嵌套调用（useItem → useOn，或 useOn 内部递归）时保存外层上下文。
    Context const saved = tCtx;

    auto* player = entity.isPlayer() ? static_cast<::Player*>(&entity) : nullptr;

    // 放置之前的拦截点（木剑选点等）：吃掉这一击时原版交互与放置都不发生。
    // 必须在设置 tCtx 之前返回，否则残留的上下文会让后续 $(setBlock) 误判成本次放置。
    if (player != nullptr) {
        if (auto const& interceptor = gInterceptor; interceptor != nullptr) {
            if (interceptor(*player, item, ::BlockPos{x, y, z}, face)) {
                tCtx = saved;
                return ::InteractionResult{::InteractionResult::Result::Success};
            }
        }
    }

    tCtx         = Context{};
    if (player != nullptr) {
        tCtx.player = player;
        tCtx.slot   = player->getSelectedItemSlot();
        // This hook has no hand argument on 1.9.9.
        auto const& mainHand = player->getCarriedItem();
        auto const& offHand = player->getOffhandSlot();
        tCtx.mainHand = &item != &offHand
                     && (&item == &mainHand || (item.matches(mainHand) && !item.matches(offHand)));
    }

    auto const result = origin(item, entity, x, y, z, face, clickPos, ctx);

    flushContext();
    tCtx = saved;
    return result;
}

ll::memory::HookRegistrar<ItemUseOnHook> gUseOnHook;

bool gInstalled{false};
bool gTransactionInstalled{false};

} // namespace

bool install() {
    if (gInstalled) {
        return true;
    }
    bool ok = true;
    try {
        // useOn 是方块放置的真正入口，装不上就没有这个功能。
        gUseOnHook.hook();
    } catch (...) {
        ok = false;
    }
    try {
        // useItem 覆盖「对空气使用物品」，属于附带；失败不影响放置。
        gUseItemHook.hook();
    } catch (...) {
    }
    if (!ok) {
        return false;
    }
    try {
        gTransactionInstalled = ItemUseTransactionHook::hook() == 0;
    } catch (...) {
    }
    ghost::setBlockFilter(&filterSetBlock, &replacementApplied);
    gInstalled = true;
    return true;
}

void uninstall() {
    ghost::setBlockFilter(nullptr);
    // 观察者/拦截器都要摘：hook 拆掉后它们不会再被调用，留着只会在下次 install 时误触发。
    gUseItemObserver = nullptr;
    if (!gInstalled) {
        return;
    }
    if (gTransactionInstalled) {
        try {
            ItemUseTransactionHook::unhook();
        } catch (...) {
        }
        gTransactionInstalled = false;
    }
    try {
        gUseOnHook.unhook();
    } catch (...) {
    }
    try {
        gUseItemHook.unhook();
    } catch (...) {
    }
    gInstalled = false;
}

bool installed() { return gInstalled; }

void setUseOnInterceptor(UseOnInterceptor fn) { gInterceptor = std::move(fn); }

bool hasUseOnInterceptor() { return gInterceptor != nullptr; }

void setUseItemObserver(UseItemObserver fn) { gUseItemObserver = std::move(fn); }

bool hasUseItemObserver() { return gUseItemObserver != nullptr; }

bool toggle(std::string const& playerName) {
    if (auto const it = gEnabled.find(playerName); it != gEnabled.end()) {
        gEnabled.erase(it);
        return false;
    }
    gEnabled.insert(playerName);
    return true;
}

bool enabledFor(std::string const& playerName) { return gEnabled.find(playerName) != gEnabled.end(); }

void clearAll() { gEnabled.clear(); }

std::size_t enabledCount() { return gEnabled.size(); }

Stats stats() { return sStats; }

std::string describe() {
    std::size_t const filled = ghost::ProjectionManager::getInstance().filledCellCount();
    char              buf[288]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "轻松放置：hook %s / 开关 %zu 人 / 放置 %llu / 候选 %llu / 改状态 %llu / 换料 %llu / 拒绝 %llu"
        " / 即时换料 %s / 会计 %llu（异常 %llu）/ 已填充格 %zu",
        gInstalled ? "开" : "关",
        gEnabled.size(),
        static_cast<unsigned long long>(sStats.useOnCalls + sStats.useItemCalls),
        static_cast<unsigned long long>(sStats.candidates),
        static_cast<unsigned long long>(sStats.replacedSameItem),
        static_cast<unsigned long long>(sStats.replacedSwap),
        static_cast<unsigned long long>(sStats.denied),
        gTransactionInstalled ? "开" : "关",
        static_cast<unsigned long long>(sStats.accounted),
        static_cast<unsigned long long>(sStats.accountMissing),
        filled
    );
    return buf;
}

} // namespace litematicabe::easyplace
