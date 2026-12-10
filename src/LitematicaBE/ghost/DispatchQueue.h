#pragma once

#include "LitematicaBE/ghost/BatchEncoder.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

class Player;

namespace litematicabe::ghost {

// 服务端线程上的假方块发包队列；管理器每 50ms 调用 pump()。
// 只有同一会话、同一玩家的任务会互相替换。
class DispatchQueue {
public:
    static DispatchQueue& getInstance();

    void start();
    void stop();
    void pump();
    [[nodiscard]] bool running() const noexcept { return mRunning; }

    using OnComplete = std::function<void(::Player&)>;
    std::size_t enqueue(
        std::uint32_t              session,
        std::int32_t               dimension,
        std::string const&         playerName,
        std::vector<EncodedPacket> packets,
        OnComplete                 onComplete = {}
    );

    void setPacketsPerTick(std::size_t count) noexcept { mBudgetPerTick = count == 0 ? 1 : count; }
    [[nodiscard]] std::size_t packetsPerTick() const noexcept { return mBudgetPerTick; }

    // 收回 ghost 前先取消相应的待发包。取消/发送失败不触发完成回调。
    void clear();
    void dropSession(std::uint32_t session);
    void dropViewer(std::uint32_t session, std::string_view playerName);
    // 玩家离线/离开维度时，取消该玩家的全部任务。
    void dropPlayer(std::string_view playerName);

    struct Stats {
        std::uint64_t ticks{};
        std::uint64_t queued{};
        std::uint64_t sent{};
        std::uint64_t dropped{};
        std::size_t   pendingJobs{};
        std::size_t   pendingPackets{};
    };

    [[nodiscard]] Stats stats() const;

private:
    DispatchQueue() = default;

    struct Job {
        std::uint32_t              session{};
        std::int32_t               dimension{};
        std::string                playerName;
        std::vector<EncodedPacket> packets;
        std::size_t                next{};
        OnComplete                 onComplete;
    };

    void drain(std::size_t budget);
    template <typename Predicate> void dropMatching(Predicate predicate);

    bool                                  mRunning{};
    std::size_t                           mBudgetPerTick{8};
    std::deque<Job>                       mJobs;
    std::chrono::steady_clock::time_point mLastPump{};

    std::uint64_t mTicks{};
    std::uint64_t mQueued{};
    std::uint64_t mSent{};
    std::uint64_t mDropped{};
};

} // namespace litematicabe::ghost
