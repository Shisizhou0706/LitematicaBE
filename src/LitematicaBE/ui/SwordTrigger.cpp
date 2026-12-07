#include "LitematicaBE/ui/SwordTrigger.h"

#include "LitematicaBE/easyplace/EasyPlace.h"
#include "LitematicaBE/ui/Menu.h"
#include "LitematicaBE/ui/MenuState.h"

#include "ll/api/memory/Hook.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/thread/ServerThreadExecutor.h"

#include "mc/network/NetworkIdentifier.h"
#include "mc/network/ServerNetworkHandler.h"
#include "mc/network/packet/AnimatePacket.h"
#include "mc/network/packet/AnimatePacketPayload.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/item/ItemStackBase.h"
#include "mc/world/level/Level.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_set>

namespace litematicabe::ui {

namespace {

constexpr char const* kSwordName = "minecraft:wooden_sword";

// 挥手和右键两条路径共用冷却，避免重复打开。
constexpr std::int64_t kSummonCooldownMs = 400;

constexpr std::int64_t kPruneIntervalMs = 5000;

// 延迟到主线程执行，避免在收包期间重入发包。
constexpr std::int64_t kDeferMs = 50;

bool gAnimatePath{};
bool gUseItemPath{};
bool gPolling{};

std::atomic<std::uint64_t> gAnimateSwings{0};
std::atomic<std::uint64_t> gSwordSwings{0};
std::atomic<bool>          gLoggedFirstTrigger{false};

bool holdingSword(::Player const& player) {
    auto const& item = player.getCarriedItem();
    if (item.isNull()) {
        return false;
    }
    return item.getTypeName() == kSwordName;
}

// 只在主线程访问 MenuState。
void onSwingMainThread(::Player& player) {
    if (!holdingSword(player)) {
        return;
    }

    auto const name  = player.getRealName();
    auto&      state = MenuState::getInstance().get(name);
    auto const now   = MenuState::nowMs();

    if (now - state.lastSummonMs < kSummonCooldownMs) {
        return;
    }
    state.lastSummonMs = now;
    ++gSwordSwings;

    if (!gLoggedFirstTrigger.exchange(true)) {
        if (auto mod = ::ll::mod::NativeMod::current()) {
            mod->getLogger().info("wooden sword gesture fired (player {})", name);
        }
    }

    summon(player);
}

// 服务端未提供 PlayerSwingEvent，Actor::swing 也不能稳定挂钩，因此监听挥手包。
using HandleAnimateFn =
    void (::ServerNetworkHandler::*)(::NetworkIdentifier const&, ::AnimatePacket const&);

HandleAnimateFn const kHandleAnimate = static_cast<HandleAnimateFn>(&::ServerNetworkHandler::$handle);

LL_TYPE_INSTANCE_HOOK(
    AnimateSwingHook,
    ll::memory::HookPriority::Normal,
    ::ServerNetworkHandler,
    kHandleAnimate,
    void,
    ::NetworkIdentifier const& source,
    ::AnimatePacket const&     packet
) {
    origin(source, packet);

    if (static_cast<::AnimatePacketPayload::Action>(packet.mAction)
        != ::AnimatePacketPayload::Action::Swing) {
        return;
    }
    ++gAnimateSwings;

    // 网络线程只复制包字段，在主线程用运行时 ID 查找玩家。
    auto const runtimeId = packet.mRuntimeId;

    ::ll::thread::ServerThreadExecutor::getDefault().executeAfter(
        [runtimeId] {
            auto level = ::ll::service::getLevel();
            if (!level) {
                return;
            }
            auto* actor = level->getRuntimeEntity(runtimeId, false);
            if (actor == nullptr || !actor->isPlayer()) {
                return;
            }
            onSwingMainThread(static_cast<::Player&>(*actor));
        },
        std::chrono::milliseconds(kDeferMs)
    );
}

ll::memory::HookRegistrar<AnimateSwingHook> gAnimateHook;

// 右键空气作为备用入口，复用轻松放置的观察回调。
void onUseItem(::Player& player, ::ItemStackBase& item) {
    if (item.isNull() || item.getTypeName() != kSwordName) {
        return;
    }
    onSwingMainThread(player);
}

void schedulePrune(std::int64_t delayMs) {
    ::ll::thread::ServerThreadExecutor::getDefault().executeAfter(
        [] {
            if (!gPolling) {
                return;
            }
            std::unordered_set<std::string> online;
            if (auto level = ::ll::service::getLevel()) {
                level->forEachPlayer([&](::Player& p) {
                    online.insert(p.getRealName());
                    return true;
                });
            }
            (void)MenuState::getInstance().prune(online);
            schedulePrune(kPruneIntervalMs);
        },
        std::chrono::milliseconds(delayMs)
    );
}

} // namespace

bool install() {
    if (gAnimatePath || gUseItemPath) {
        return true;
    }

    // 安装过程不一定报告失败，用挥手计数确认钩子是否生效。
    try {
        gAnimateHook.hook();
        gAnimatePath = true;
    } catch (...) {
        gAnimatePath = false;
    }

    if (easyplace::installed()) {
        easyplace::setUseItemObserver(&onUseItem);
        gUseItemPath = true;
    }

    if ((gAnimatePath || gUseItemPath) && !gPolling) {
        gPolling = true;
        schedulePrune(kPruneIntervalMs);
    }
    return gAnimatePath || gUseItemPath;
}

void uninstall() {
    if (gAnimatePath) {
        try {
            gAnimateHook.unhook();
        } catch (...) {
        }
        gAnimatePath = false;
    }
    if (gUseItemPath) {
        easyplace::setUseItemObserver(nullptr);
        gUseItemPath = false;
    }
    gPolling = false;
}

bool installed() { return gAnimatePath || gUseItemPath; }

char const* activePath() {
    if (gAnimatePath && gUseItemPath) {
        return "animate+useitem";
    }
    if (gAnimatePath) {
        return "animate";
    }
    if (gUseItemPath) {
        return "useitem";
    }
    return "";
}

TriggerStats triggerStats() {
    TriggerStats stats;
    stats.animateSwings = gAnimateSwings.load(std::memory_order_relaxed);
    stats.swordSwings   = gSwordSwings.load(std::memory_order_relaxed);
    return stats;
}

} // namespace litematicabe::ui
