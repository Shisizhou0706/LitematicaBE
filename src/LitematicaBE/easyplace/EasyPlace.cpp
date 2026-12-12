#include "LitematicaBE/easyplace/EasyPlace.h"
#include "LitematicaBE/core/place/PlaceGuard.h"
#include "LitematicaBE/ghost/BlockHook.h"
#include "LitematicaBE/ghost/CellWrite.h"
#include "LitematicaBE/ghost/ProjectionManager.h"
#include "LitematicaBE/mapping/RedstonePlacement.h"
#include "LitematicaBE/ui/MenuState.h"

#include "ll/api/base/ScopedValue.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerPlaceBlockEvent.h"
#include "ll/api/memory/Hook.h"

#include "mc/network/MinecraftPackets.h"
#include "mc/network/packet/AnimatePacket.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorSwingSource.h"
#include "mc/world/actor/player/AbilitiesIndex.h"
#include "mc/world/actor/player/Inventory.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/gamemode/GameMode.h"
#include "mc/world/gamemode/InteractionResult.h"
#include "mc/world/gamemode/SurvivalMode.h"
#include "mc/world/inventory/transaction/InventoryTransactionError.h"
#include "mc/world/inventory/transaction/ItemUseInventoryTransaction.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/ItemUseMethod.h"
#include "mc/world/item/ItemUsedOnEventContext.h"
#include "mc/world/item/HandSlot.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/GameType.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockType.h"
#include "mc/world/phys/AABB.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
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

bool samePlacementMaterial(::BlockType const& incoming, ::BlockType const& target) {
    return &incoming == &target || mapping::redstonePlacementItemName(incoming.getTypeName())
        == mapping::redstonePlacementItemName(target.getTypeName());
}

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
    bool      replacedBlock{};
    // 本次真正落下了真方块的格。
    std::vector<::BlockPos> filled;
    std::optional<PlacedPair> pair;
};

thread_local Context tCtx{};

struct EquippedPlacement {
    ::BlockPos pos;
    ::Block const& target;
};

// 生命周期和原版物品使用事务一致，离开 handle 前完成净额修正。
struct PlacementTransaction {
    ::Player& player;
    int slot;
    std::optional<::ItemStack> handBefore;
    std::unordered_map<::BlockType const*, int> materials;
    bool triedEquip{};
    std::optional<EquippedPlacement> equipped;
};

thread_local PlacementTransaction* tPlacement = nullptr;
std::unordered_map<std::string, std::int64_t> gLastNoticeMs;

std::int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()
    )
        .count();
}

void notifyMissing(::Player& player, ::BlockType const& target, bool noSpace = false) {
    auto const now  = nowMs();
    auto&      last = gLastNoticeMs[player.getRealName()];
    if (now - last < 1500) {
        return;
    }
    last = now;
    player.sendMessage(noSpace
        ? "§e[投影] 背包没有空槽来换上 §f" + target.getTypeName() + "§e，已阻止这次放置§r"
        : "§e[投影] 背包和潜影盒里都没有 §f" + target.getTypeName() + "§e，已阻止这次放置§r");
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
    context.replacedBlock = true;
    auto* transaction = tPlacement;
    if (!transaction || context.player != &transaction->player || !context.mainHand
        || !transaction->handBefore || context.slot != transaction->slot
        || context.player->getPlayerGameType() == ::GameType::Creative
        || samePlacementMaterial(incoming.getBlockType(), target.getBlockType())) {
        return;
    }

    ++transaction->materials[&target.getBlockType()];
    context.filled.push_back(pos);
    ++sStats.replacedSwap;
}

bool flushContext() {
    bool replacedBlock = tCtx.replacedBlock;
    if (tCtx.player != nullptr) {
        if (auto const& pair = tCtx.pair) {
            auto& source = tCtx.player->getDimensionBlockSource();
            if (source.getBlock(pair->anchor) == *pair->anchorTarget
                && source.getBlock(pair->other) == *pair->otherTarget) {
                tCtx.filled.push_back(pair->anchor);
                tCtx.filled.push_back(pair->other);
            } else {
                replacedBlock = false;
            }
        }
        for (auto const& cell : tCtx.filled) {
            ghost::ProjectionManager::getInstance().onCellFilled(cell.x, cell.y, cell.z, *tCtx.player);
        }
    }
    tCtx = Context{};
    return replacedBlock;
}

void sendPlacementSwing(::Player& player, ::HandSlot handSlot) {
    auto packet = ::MinecraftPackets::createPacket(::MinecraftPacketIds::Animate);
    if (!packet) {
        return;
    }
    auto& animate = static_cast<::AnimatePacket&>(*packet);
    animate.mRuntimeId = player.getRuntimeID();
    animate.mAction = ::AnimatePacketPayload::Action::Swing;
    animate.mData = 0.0f;
    animate.mSwingSource = std::optional{::ActorSwingSource::Build};
    animate.mHandSlot = handSlot;
    player.sendNetworkPacket(animate);
}

::Block const* projectedBlockAt(::Player const& player, ::BlockPos const& pos) {
    ::Block const* target = nullptr;
    (void)ghost::ProjectionManager::getInstance().targetBlockAt(pos.x, pos.y, pos.z, player, target);
    return target;
}

bool equippedPlacementMatches(::Player& player, EquippedPlacement const& placement) {
    auto const& [pos, target] = placement;
    auto& source = player.getDimensionBlockSource();
    if (!mapping::matchesAssistPlacement(source.getBlock(pos), target)) return false;
    auto part = place::pairPart(target);
    if (!part) return true;
    int const sign = part->secondary ? -1 : 1;
    ::BlockPos const other{pos.x + sign * part->dx, pos.y + sign * part->dy, pos.z + sign * part->dz};
    auto const* otherTarget = projectedBlockAt(player, other);
    return otherTarget && source.getBlock(other) == *otherTarget;
}

struct AirPlacementTarget {
    ::BlockPos pos;
    ::Block const& block;
    uchar face;
};

std::optional<AirPlacementTarget> pickAirPlacementTarget(::Player& player, ::BlockSource& source) {
    constexpr int reach = 6;
    auto const feet = player.getFeetPos();
    auto const look = player.getViewVector();
    // EasyPlace 用固定眼高，沿射线跳过实体格，直到找到投影中的空格。
    std::array<double, 3> const origin{feet.x, feet.y + 1.6, feet.z};
    std::array<double, 3> const direction{look.x, look.y, look.z};
    constexpr std::array<uchar, 3> negativeFaces{4, 0, 2};
    constexpr std::array<uchar, 3> positiveFaces{5, 1, 3};
    std::array<int, 3> cell{}, endCell{}, step{};
    std::array<double, 3> next{}, interval{};
    for (std::size_t axis = 0; axis < cell.size(); ++axis) {
        auto const end = origin[axis] + direction[axis] * reach;
        if (!std::isfinite(end)) return std::nullopt;
        cell[axis] = static_cast<int>(std::floor(origin[axis]));
        endCell[axis] = static_cast<int>(std::floor(end));
        step[axis] = (direction[axis] > 0) - (direction[axis] < 0);
        if (step[axis] == 0) {
            next[axis] = interval[axis] = std::numeric_limits<double>::infinity();
            continue;
        }
        auto const boundary = cell[axis] + (step[axis] > 0);
        next[axis] = (boundary - origin[axis]) / direction[axis];
        interval[axis] = 1.0 / std::abs(direction[axis]);
    }

    uchar face = 1;
    for (int visited = 0; visited < reach * 4; ++visited) {
        ::BlockPos const pos{cell[0], cell[1], cell[2]};
        if (pos.y >= source.getMinHeight() && pos.y < source.getMaxHeight()
            && source.getChunkAt(pos) && source.getBlock(pos).isAir()) {
            ::Block const* block = nullptr;
            if (ghost::ProjectionManager::getInstance().targetBlockAt(
                    pos.x, pos.y, pos.z, player, block, true
                ) && block && !block->isAir()) {
                return AirPlacementTarget{pos, *block, face};
            }
        }

        // 与 EasyPlace 一致，射线同时跨界时依次优先推进 Z、Y、X。
        std::size_t const axis = next[0] < next[1] && next[0] < next[2] ? 0 : (next[1] < next[2] ? 1 : 2);
        if (next[axis] >= reach) break;
        face = step[axis] > 0 ? negativeFaces[axis] : positiveFaces[axis];
        cell[axis] += step[axis];
        next[axis] += interval[axis];
        if (cell == endCell) break;
    }
    return std::nullopt;
}

void tryAirPlacement(::Player& player, ui::PlayerUiState& state) {
    // 留出原版长按续放的间隔，同时合并短时间内重复到达的放置请求。
    constexpr std::int64_t minIntervalMs = 150;
    ++sStats.airRequests;
    if (nowMs() < state.nextAirPlacementMs) {
        ++sStats.airThrottled;
        return;
    }

    auto const gameType = player.getPlayerGameType();
    bool const creative = gameType == ::GameType::Creative;
    if ((!creative && gameType != ::GameType::Survival) || !player.isAlive()
        || !player.canUseAbility(::AbilitiesIndex::Build)) return;

    auto& source = player.getDimensionBlockSource();
    auto const target = pickAirPlacementTarget(player, source);
    if (!target) return;
    auto const& [pos, block, face] = *target;
    auto const& type = block.getBlockType();
    if (place::pairPart(block) || place::isFluidType(type) || !block.canSurvive(source, pos)) return;

    ::ItemStack material;
    material.reinit(block, 1);
    if (material.isNull() || !source.checkBlockPermissions(player, pos, face, material, false)) return;

    auto const corner = ::Vec3{static_cast<float>(pos.x), static_cast<float>(pos.y), static_cast<float>(pos.z)};
    ::AABB const cell{corner, corner + ::Vec3{1.0f, 1.0f, 1.0f}};
    if (cell.intersects(player.getAABB())) return;

    auto& events = ll::event::EventBus::getInstance();
    ll::event::PlayerPlacingBlockEvent placing{player, pos, face};
    events.publish(placing);
    if (placing.isCancelled() || &player.getDimensionBlockSource() != &source || !source.getChunkAt(pos)) return;

    auto& inventory = player.getInventory();
    auto const& previous = source.getBlock(pos);
    if (!previous.isAir() || !source.getExtraBlock(pos).isAir()) return;
    if (!creative && !place::hasBlockItem(inventory, type)) {
        notifyMissing(player, type);
        return;
    }

    ll::ScopedValue noPlacementContext{tCtx.player, static_cast<::Player*>(nullptr)};
    auto const written = ghost::detail::writeCell(source, pos, block, nullptr);
    if (!written.primaryOk || (!creative && place::takeBlockItem(inventory, type, 1) != 1)) {
        // 只回滚本次写入的类型，避免覆盖其他插件接管写入后的状态。
        if (source.getBlock(pos).getTypeName() == block.getTypeName()) {
            (void)ghost::detail::writeCell(source, pos, previous, nullptr);
        }
        return;
    }

    auto const placedAtMs = nowMs();
    if (state.nextAirPlacementMs != 0) {
        auto const gapMs = placedAtMs - state.nextAirPlacementMs + minIntervalMs;
        if (sStats.airShortestGapMs == 0 || gapMs < sStats.airShortestGapMs) sStats.airShortestGapMs = gapMs;
    }
    state.nextAirPlacementMs = placedAtMs + minIntervalMs;
    ++sStats.airPlaced;
    if (!creative) player.sendInventory(false);
    ghost::ProjectionManager::getInstance().onCellFilled(pos.x, pos.y, pos.z, player);
    sendPlacementSwing(player, ::HandSlot::Mainhand);
    events.publish(ll::event::PlayerPlacedBlockEvent{player, pos, block});
}

// setBlock 过滤

} // namespace

ghost::SetBlockVerdict
filterSetBlock(::BlockSource& source, ::BlockPos const& pos, ::Block const& incoming, ::Block const*& out) {
    out = nullptr;
    auto& ctx = tCtx;
    if (ctx.player == nullptr) {
        return ghost::SetBlockVerdict::Pass; // 不是玩家放置
    }
    if (incoming.isAir() || source.getDimensionId() != ctx.player->getDimensionId()) {
        return ghost::SetBlockVerdict::Pass;
    }

    ::Block const* target = nullptr;
    if (!ghost::ProjectionManager::getInstance().targetBlockAt(pos.x, pos.y, pos.z, *ctx.player, target)) {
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
        if (!ghost::ProjectionManager::getInstance().targetBlockAt(
                partnerPos.x, partnerPos.y, partnerPos.z, *ctx.player, partner
            )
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
    if (samePlacementMaterial(*incomingType, *targetType)) {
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
    using Action = ::ItemUseInventoryTransaction::ActionType;
    auto const action = static_cast<Action>(this->mActionType);
    auto const name = player.getRealName();
    if ((action != Action::Use && action != Action::Place) || !enabledFor(name)) {
        return origin(player, isSenderAuthority);
    }
    if (action == Action::Use) {
        if (this->mHand != ::HandSlot::Mainhand || this->mSlot != player.getSelectedItemSlot()
            || !ui::MenuState::getInstance().get(name).airPlacementEnabled) {
            return origin(player, isSenderAuthority);
        }

        auto const& held = player.getCarriedItem();
        auto const* item = held.isNull() ? nullptr : held.mItem.get();
        if (!item || item->mBlockType == nullptr) {
            return origin(player, isSenderAuthority);
        }

        int const count = held.mCount;
        auto const result = origin(player, isSenderAuthority);
        auto const& current = player.getCarriedItem();
        if (result == ::InventoryTransactionError::NoError && this->mSlot == player.getSelectedItemSlot()
            && !current.isNull() && current.mItem.get() == item && current.mCount == count) {
            tryAirPlacement(player, ui::MenuState::getInstance().get(name));
        }
        return result;
    }

    PlacementTransaction transaction{player, this->mSlot};
    auto const result = [&] {
        ll::ScopedValue active{tPlacement, &transaction};
        return origin(player, isSenderAuthority);
    }();
    ll::ScopedValue inactive{tPlacement, nullptr};
    settlePlacement(transaction);
    if (transaction.equipped) {
        player.sendInventory(true);
        if (result == ::InventoryTransactionError::NoError && equippedPlacementMatches(player, *transaction.equipped)) {
            sendPlacementSwing(player, ::HandSlot::Mainhand);
        }
    }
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

std::optional<::InteractionResult>
equipForUseOn(::Player& player, ::ItemStack& item, ::BlockPos const& at, uchar face, ::HandSlot handSlot) {
    auto* transaction = tPlacement;
    static constexpr std::array<::BlockPos, 6> offsets{{
        {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}
    }};
    if (!transaction || &transaction->player != &player || transaction->triedEquip || face >= offsets.size()
        || handSlot != ::HandSlot::Mainhand || transaction->slot != player.getSelectedItemSlot()) {
        return std::nullopt;
    }
    // 生存模式的 useItemOn 可能再调用 GameMode 实现，同一笔事务只选一次物品。
    transaction->triedEquip = true;

    auto& source = player.getDimensionBlockSource();
    auto const accessible = [&source](::BlockPos const& pos) {
        return pos.y >= source.getMinHeight() && pos.y < source.getMaxHeight() && source.getChunkAt(pos) != nullptr;
    };
    if (!accessible(at)) return std::nullopt;
    auto const& clicked = source.getBlock(at);
    if (!player.isSneaking() && clicked.getBlockType().isInteractiveBlock()) return std::nullopt;

    ::BlockPos pos = at;
    if (!place::isReplaceableForPrint(clicked, nullptr, 0)) pos = at + offsets[face];
    auto const* target = projectedBlockAt(player, pos);
    if (!target || !accessible(pos) || place::isFluidType(target->getBlockType())
        || place::stackIsBlockType(item, target->getBlockType())) {
        return std::nullopt;
    }
    auto const& current = source.getBlock(pos);
    if (current == *target || !place::isReplaceableForPrint(current, nullptr, 0)) return std::nullopt;
    if (gInterceptor && gInterceptor(player, item, at, face)) return ::InteractionResult{true, false};
    if (auto const pair = place::pairPart(*target); pair && pair->secondary) {
        // 从门上半或床头开始会把基准格放错，交互须指向下半或床尾。
        return ::InteractionResult{false, false};
    }

    auto& inventory = player.getInventory();
    place::ShulkerMaterialIndex shulkers{inventory};
    bool const creative = player.getPlayerGameType() == ::GameType::Creative;
    auto const equipped = place::equipPlacementItem(
        player, *target, shulkers, place::HotbarSelection::KeepCurrent, creative
    );
    if (equipped == place::EquipResult::Missing && creative) return std::nullopt;
    if (equipped == place::EquipResult::Missing || equipped == place::EquipResult::NoSpace) {
        notifyMissing(player, target->getBlockType(), equipped == place::EquipResult::NoSpace);
        ++sStats.denied;
        return ::InteractionResult{false, false};
    }

    // 原版继续使用本次事务的槽位，并按传入的新物品消耗一份材料。
    auto const& selected = inventory.getItem(transaction->slot);
    if (&item != &selected) item = selected;
    if (equipped == place::EquipResult::Changed) {
        transaction->equipped.emplace(pos, *target);
        player.sendInventory(true);
    }
    return std::nullopt;
}

LL_TYPE_INSTANCE_HOOK(
    GameModeUseOnHook,
    ll::memory::HookPriority::Highest,
    ::GameMode,
    &::GameMode::$useItemOn,
    ::InteractionResult,
    ::ItemStack& item,
    ::BlockPos const& at,
    uchar face,
    ::Vec3 const& hit,
    ::HandSlot handSlot,
    ::Block const* targetBlock,
    bool isFirstEvent
) {
    if (auto result = equipForUseOn(this->mPlayer, item, at, face, handSlot)) return *result;
    return origin(item, at, face, hit, handSlot, targetBlock, isFirstEvent);
}

LL_TYPE_INSTANCE_HOOK(
    SurvivalUseOnHook,
    ll::memory::HookPriority::Highest,
    ::SurvivalMode,
    &::SurvivalMode::$useItemOn,
    ::InteractionResult,
    ::ItemStack& item,
    ::BlockPos const& at,
    uchar face,
    ::Vec3 const& hit,
    ::HandSlot handSlot,
    ::Block const* targetBlock,
    bool isFirstEvent
) {
    if (auto result = equipForUseOn(this->mPlayer, item, at, face, handSlot)) return *result;
    return origin(item, at, face, hit, handSlot, targetBlock, isFirstEvent);
}

// 右键方块经过 Item::useOn，这里记录玩家供 setBlock 过滤器使用。
LL_TYPE_INSTANCE_HOOK(
    ItemUseOnHook,
    ll::memory::HookPriority::Highest,
    ::Item,
    &::Item::useOn,
    ::InteractionResult,
    ::ItemStack&             item,
    ::Actor&                 entity,
    ::BlockPos const&        pos,
    uchar                    face,
    ::HandSlot               handSlot,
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
            if (interceptor(*player, item, pos, face)) {
                tCtx = saved;
                return ::InteractionResult{true, false};
            }
        }
    }

    tCtx         = Context{};
    if (player != nullptr) {
        tCtx.player = player;
        tCtx.slot   = player->getSelectedItemSlot();
        tCtx.mainHand = handSlot == ::HandSlot::Mainhand;
    }

    auto const result = origin(item, entity, pos, face, handSlot, clickPos, ctx);

    bool const replacedBlock = flushContext();
    tCtx = saved;
    auto const* transaction = tPlacement;
    bool const switched = transaction && &transaction->player == player && transaction->equipped.has_value();
    if (player != nullptr && result.mSuccess && replacedBlock && !switched) {
        sendPlacementSwing(*player, handSlot);
    }
    return result;
}

ll::memory::HookRegistrar<ItemUseOnHook> gUseOnHook;

bool gInstalled{false};
bool gTransactionInstalled{false};
bool gGameModeUseOnInstalled{false};
bool gSurvivalUseOnInstalled{false};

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
    if (gTransactionInstalled) {
        try {
            gGameModeUseOnInstalled = GameModeUseOnHook::hook() == 0;
        } catch (...) {
        }
        try {
            gSurvivalUseOnInstalled = SurvivalUseOnHook::hook() == 0;
        } catch (...) {
        }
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
    if (gSurvivalUseOnInstalled) {
        try {
            SurvivalUseOnHook::unhook();
        } catch (...) {
        }
        gSurvivalUseOnInstalled = false;
    }
    if (gGameModeUseOnInstalled) {
        try {
            GameModeUseOnHook::unhook();
        } catch (...) {
        }
        gGameModeUseOnInstalled = false;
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
        " / 自动换手 %d/2 / 即时换料 %s / 会计 %llu（异常 %llu）/ 已填充格 %zu",
        gInstalled ? "开" : "关",
        gEnabled.size(),
        static_cast<unsigned long long>(sStats.useOnCalls + sStats.useItemCalls),
        static_cast<unsigned long long>(sStats.candidates),
        static_cast<unsigned long long>(sStats.replacedSameItem),
        static_cast<unsigned long long>(sStats.replacedSwap),
        static_cast<unsigned long long>(sStats.denied),
        gGameModeUseOnInstalled + gSurvivalUseOnInstalled,
        gTransactionInstalled ? "开" : "关",
        static_cast<unsigned long long>(sStats.accounted),
        static_cast<unsigned long long>(sStats.accountMissing),
        filled
    );
    return buf;
}

} // namespace litematicabe::easyplace
