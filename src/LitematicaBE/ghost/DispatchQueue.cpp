#include "LitematicaBE/ghost/DispatchQueue.h"

#include "LitematicaBE/ghost/PacketSender.h"

#include "ll/api/service/Bedrock.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <algorithm>
#include <utility>

namespace litematicabe::ghost {

namespace {
constexpr auto kServerTick = std::chrono::milliseconds(50);
constexpr std::size_t kMaxCatchupTicks = 40; // 至多补发两秒的预算。
}

DispatchQueue& DispatchQueue::getInstance() {
    static DispatchQueue instance;
    return instance;
}

void DispatchQueue::start() {
    if (!mRunning) {
        mLastPump = std::chrono::steady_clock::now();
        mRunning = true;
    }
}

void DispatchQueue::stop() {
    mRunning = false;
    clear();
}

void DispatchQueue::pump() {
    if (!mRunning) {
        return;
    }
    auto const now = std::chrono::steady_clock::now();
    auto const elapsedTicks = (now - mLastPump) / kServerTick;
    if (elapsedTicks <= 0) {
        return;
    }
    auto const budgetTicks = std::min(kMaxCatchupTicks, static_cast<std::size_t>(elapsedTicks));
    mLastPump += kServerTick * elapsedTicks;
    drain(budgetTicks * mBudgetPerTick);
}

std::size_t DispatchQueue::enqueue(
    std::uint32_t              session,
    std::int32_t               dimension,
    std::string const&         playerName,
    std::vector<EncodedPacket> packets,
    OnComplete                 onComplete
) {
    dropViewer(session, playerName);
    if (!mRunning || packets.empty()) {
        return 0;
    }
    auto const count = packets.size();
    mQueued += count;
    mJobs.push_back(Job{session, dimension, playerName, std::move(packets), 0, std::move(onComplete)});
    return count;
}

template <typename Predicate>
void DispatchQueue::dropMatching(Predicate predicate) {
    std::erase_if(mJobs, [&](Job const& job) {
        if (!predicate(job)) {
            return false;
        }
        mDropped += job.packets.size() - job.next;
        return true;
    });
}

void DispatchQueue::clear() {
    dropMatching([](Job const&) { return true; });
}

void DispatchQueue::dropSession(std::uint32_t session) {
    dropMatching([&](Job const& job) { return job.session == session; });
}

void DispatchQueue::dropViewer(std::uint32_t session, std::string_view playerName) {
    dropMatching([&](Job const& job) { return job.session == session && job.playerName == playerName; });
}

void DispatchQueue::dropPlayer(std::string_view playerName) {
    dropMatching([&](Job const& job) { return job.playerName == playerName; });
}

void DispatchQueue::drain(std::size_t budget) {
    auto level = ::ll::service::getLevel();
    if (mJobs.empty() || !level) {
        return;
    }
    auto& sender = PacketSender::getInstance();
    ++mTicks;
    while (budget > 0 && !mJobs.empty()) {
        auto& job = mJobs.front();
        ::Player* recipient = nullptr;
        level->forEachPlayer([&](::Player& player) {
            if (player.getRealName() == job.playerName &&
                static_cast<std::int32_t>(player.getDimensionId()) == job.dimension) {
                recipient = &player;
                return false;
            }
            return true;
        });
        if (recipient == nullptr) {
            mDropped += job.packets.size() - job.next;
            mJobs.pop_front();
            continue;
        }
        bool failed = false;
        while (budget > 0 && job.next < job.packets.size()) {
            auto const& packet = job.packets[job.next];
            --budget;
            if (!sender.send(*recipient, packet.packetId, packet.body)) {
                mDropped += job.packets.size() - job.next;
                failed = true;
                break;
            }
            ++job.next;
            ++mSent;
        }
        if (failed) {
            mJobs.pop_front();
        } else if (job.next == job.packets.size()) {
            auto complete = std::move(job.onComplete);
            mJobs.pop_front();
            if (complete) {
                complete(*recipient);
            }
        }
    }
}

DispatchQueue::Stats DispatchQueue::stats() const {
    Stats stats{mTicks, mQueued, mSent, mDropped, mJobs.size(), 0};
    for (auto const& job : mJobs) {
        stats.pendingPackets += job.packets.size() - job.next;
    }
    return stats;
}

} // namespace litematicabe::ghost
