#include "LitematicaBE/ghost/ProjectionManager.h"

#include "LitematicaBE/ghost/BlockHook.h"
#include "LitematicaBE/ghost/DispatchQueue.h"
#include "LitematicaBE/ghost/Wireframe.h"

#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/thread/ServerThreadExecutor.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <chrono>
#include <cmath>

namespace litematicabe::ghost {
namespace {
constexpr std::int32_t kTeleportThreshold = 64;
constexpr std::int64_t kPollIntervalMs = 1000;
constexpr std::int64_t kPumpIntervalMs = 50;
constexpr std::uint32_t kResendHeartbeat = 300; // 每 300 次轮询，全量补发一次。
}

void ProjectionManager::start() {
    if (mPolling) {
        return;
    }
    installBlockChangedHook();
    // Level::getDimension 在本服务端始终返回空，放置需要一个真实的 BlockSource：
    // 靠 hook BlockSource:: 在第一次世界访问时捕获。
    installBlockSourceCapture();
    mPolling = true;
    ++mRunGeneration;
    DispatchQueue::getInstance().start();
    schedulePoll(kPollIntervalMs);
    schedulePump(kPumpIntervalMs);

    if (auto mod = ::ll::mod::NativeMod::current()) {
        mod->getLogger().info("projection manager started (block hook + 1s player poll)");
    }
}

void ProjectionManager::stop() {
    if (!mPolling) {
        return;
    }
    mPolling = false;
    ++mRunGeneration;
    for (auto& [id, session] : mSessions) {
        (void)id;
        session->invalidateDisplay();
        session->mViewers.clear();
    }
    mSeenDimension.clear();
    mSeenAlive.clear();
    mSeenPos.clear();
    mPendingResend.clear();
    mPollTicks = 0;
    DispatchQueue::getInstance().stop();
    Wireframe::getInstance().hideAll();
    uninstallBlockChangedHook();
    stopBlockSourceCapture();
}

void ProjectionManager::schedulePoll(std::int64_t delayMs) {
    ::ll::thread::ServerThreadExecutor::getDefault().executeAfter(
        [generation = mRunGeneration]() {
            auto& manager = ProjectionManager::getInstance();
            if (!manager.mPolling || manager.mRunGeneration != generation) {
                return;
            }
            manager.pollPlayers();
            manager.schedulePoll(kPollIntervalMs);
        },
        std::chrono::milliseconds(delayMs)
    );
}

void ProjectionManager::schedulePump(std::int64_t delayMs) {
    // 发包队列要平滑（8 包/50ms），玩家状态检测没必要这么勤 —— 所以两条定时器分开。
    ::ll::thread::ServerThreadExecutor::getDefault().executeAfter(
        [generation = mRunGeneration]() {
            auto& manager = ProjectionManager::getInstance();
            if (!manager.mPolling || manager.mRunGeneration != generation) {
                return;
            }
            DispatchQueue::getInstance().pump();
            manager.schedulePump(kPumpIntervalMs);
        },
        std::chrono::milliseconds(delayMs)
    );
}

void ProjectionManager::pollPlayers() {
    auto level = ::ll::service::getLevel();
    if (!level) {
        return;
    }

    ++mPollTicks;
    // 兜底心跳：5 分钟一次全量补发（正常情况下进服/重生/传送/换维度都会被下面的信号捕获）。
    bool const heartbeat = (mPollTicks % kResendHeartbeat) == 0;
    bool audienceChanged = heartbeat;

    std::unordered_set<std::string> online;
    level->forEachPlayer([&](::Player& player) {
        auto const name = player.getRealName();
        online.insert(name);

        auto const dimension      = static_cast<std::int32_t>(player.getDimensionId());
        auto const seenDim        = mSeenDimension.find(name);
        bool const isNew          = seenDim == mSeenDimension.end();
        bool const dimensionMoved = !isNew && seenDim->second != dimension;
        mSeenDimension[name]      = dimension;

        // 重生：Actor::isDead() 由 true 变 false。
        bool const alive     = !player.isDead();
        auto const aliveIt   = mSeenAlive.find(name);
        bool const respawned = aliveIt != mSeenAlive.end() && !aliveIt->second && alive;
        mSeenAlive[name]     = alive;

        // 大跨度位移（传送/跨维度回程）会让客户端重建区块。
        auto const   pos = player.getPosition();
        PosKey const now{
            static_cast<std::int32_t>(std::floor(pos.x)),
            static_cast<std::int32_t>(std::floor(pos.y)),
            static_cast<std::int32_t>(std::floor(pos.z))
        };
        bool teleported = false;
        if (auto const posIt = mSeenPos.find(name); posIt != mSeenPos.end()) {
            auto const& prev = posIt->second;
            teleported       = std::abs(now.x - prev.x) > kTeleportThreshold
                       || std::abs(now.y - prev.y) > kTeleportThreshold
                       || std::abs(now.z - prev.z) > kTeleportThreshold;
        }
        mSeenPos[name] = now;

        if (dimensionMoved || respawned || teleported) {
            forgetViewer(name);
        }
        if (isNew || dimensionMoved || respawned || teleported) {
            audienceChanged = true;
            mPendingResend.insert(name);
            return true;
        }

        if (auto const pending = mPendingResend.find(name); pending != mPendingResend.end()) {
            mPendingResend.erase(pending);
            sendCachedTo(player);
            return true;
        }

        if (heartbeat) {
            sendCachedTo(player);
        }
        return true;
    });

    for (auto it = mSeenDimension.begin(); it != mSeenDimension.end();) {
        if (!online.contains(it->first)) {
            forgetViewer(it->first);
            audienceChanged = true;
            mSeenAlive.erase(it->first);
            mSeenPos.erase(it->first);
            mPendingResend.erase(it->first);
            it = mSeenDimension.erase(it);
        } else {
            ++it;
        }
    }
    if (audienceChanged) {
        refreshWireframes();
    }
}

void ProjectionManager::forgetViewer(std::string const& name) {
    DispatchQueue::getInstance().dropPlayer(name);
    for (auto& [id, session] : mSessions) {
        (void)id;
        session->mViewers.erase(name);
    }
}

} // namespace litematicabe::ghost
