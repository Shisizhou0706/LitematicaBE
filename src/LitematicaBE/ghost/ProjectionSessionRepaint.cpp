#include "LitematicaBE/ghost/ProjectionSession.h"

#include "LitematicaBE/ghost/PacketSender.h"
#include "LitematicaBE/ghost/ProjectionManager.h"

#include "ll/api/service/Bedrock.h"
#include "ll/api/thread/ServerThreadExecutor.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"

#include <chrono>

namespace litematicabe::ghost {
namespace {

// 等引擎的方块更新先到客户端，再做 ghost 补偿。
constexpr auto kBreakRepaintDelay = std::chrono::milliseconds(150);
constexpr auto kFilledCorrectionDelay = std::chrono::milliseconds(60);

std::int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::size_t sendChanges(::Player& player, std::vector<HoloBlockChange> const& changes) {
    if (changes.empty()) {
        return 0;
    }
    std::vector<EncodedPacket> packets;
    BatchEncoder::getInstance().encode(changes, packets);
    auto& sender = PacketSender::getInstance();
    std::size_t sent = 0;
    for (auto const& packet : packets) {
        if (sender.send(player, packet.packetId, packet.body)) {
            ++sent;
        }
    }
    return sent;
}

} // namespace

void ProjectionSession::requestRepaint(std::int32_t x, std::int32_t y, std::int32_t z) {
    auto const it = mIndex.find(packKey(x, y, z));
    if (it == mIndex.end()) {
        return;
    }
    mFilledCells.erase(it->second);
    mBrokenAt[it->second] = nowMs();
    if (isShownY(y)) {
        repaintOne(x, y, z);
    }
}

bool ProjectionSession::brokenRecently(
    std::int32_t x,
    std::int32_t y,
    std::int32_t z,
    std::int64_t cooldownMs
) const {
    if (cooldownMs <= 0) {
        return false;
    }
    auto const it = mIndex.find(packKey(x, y, z));
    if (it == mIndex.end()) {
        return false;
    }
    auto const broken = mBrokenAt.find(it->second);
    return broken != mBrokenAt.end() && nowMs() - broken->second < cooldownMs;
}

void ProjectionSession::markFilled(std::int32_t x, std::int32_t y, std::int32_t z) {
    if (!mActive) {
        return;
    }
    if (auto const it = mIndex.find(packKey(x, y, z)); it != mIndex.end()) {
        mFilledCells.insert(it->second);
        mFilledSubchunks.insert(packKey(x >> 4, y >> 4, z >> 4));
    }
}

bool ProjectionSession::isFilled(std::int32_t x, std::int32_t y, std::int32_t z) const {
    auto const it = mIndex.find(packKey(x, y, z));
    return it != mIndex.end() && mFilledCells.contains(it->second);
}

std::uint32_t ProjectionSession::ghostRuntimeIdAt(std::int32_t x, std::int32_t y, std::int32_t z) const {
    auto const it = mIndex.find(packKey(x, y, z));
    return it == mIndex.end() || mBlocks[it->second].hidden ? 0 : mBlocks[it->second].runtimeId;
}

std::size_t ProjectionSession::correctFilledFor(::Player& player) {
    if (!mActive || mFilledCells.empty() || !acceptsViewer(player)) {
        return 0;
    }
    auto& source = player.getDimensionBlockSource();
    std::vector<HoloBlockChange> changes;
    changes.reserve(mFilledCells.size());
    for (auto const index : mFilledCells) {
        auto const& entry = mBlocks[index];
        if (entry.hidden || !isShownY(entry.y)) {
            continue;
        }
        ::BlockPos const pos{entry.x, entry.y, entry.z};
        if (!source.getChunkAt(pos)) {
            continue;
        }
        auto const& block = source.getBlock(pos);
        if (!block.isAir()) {
            changes.push_back({entry.x, entry.y, entry.z, static_cast<std::uint32_t>(block.mNetworkId),
                               BatchEncoder::kUpdateFlags, 0, 0});
        }
    }
    return sendChanges(player, changes);
}

std::vector<HoloBlockChange> ProjectionSession::ghostChanges(
    ::BlockSource& source, std::span<std::uint32_t const> indices
) const {
    if (indices.empty()) {
        return {};
    }
    // 每批方块属于同一子区块，只需检查一次区块是否加载。
    auto const& first = mBlocks[indices.front()];
    if (!source.getChunkAt(::BlockPos{first.x, first.y, first.z})) {
        return {};
    }
    std::vector<HoloBlockChange> changes;
    changes.reserve(indices.size());
    for (auto const index : indices) {
        auto const& entry = mBlocks[index];
        if (!entry.hidden && isShownY(entry.y) && source.getBlock(::BlockPos{entry.x, entry.y, entry.z}).isAir()) {
            changes.push_back({entry.x, entry.y, entry.z, entry.runtimeId, BatchEncoder::kUpdateFlags, 0, 0});
        }
    }
    return changes;
}

std::size_t ProjectionSession::repaintSubchunkKeyFor(::Player& player, std::uint64_t subKey) {
    if (!mActive || !acceptsViewer(player)) {
        return 0;
    }
    auto const subIt = mSubchunkCells.find(subKey);
    if (subIt == mSubchunkCells.end()) {
        return 0;
    }
    return sendChanges(player, ghostChanges(player.getDimensionBlockSource(), subIt->second));
}

void ProjectionSession::correctAfterPlacement(::Player& player) {
    if (!mActive || mFilledCells.empty() || mShownIndices.empty() || !acceptsViewer(player) ||
        !mViewers.contains(player.getRealName())) {
        return;
    }
    correctFilledFor(player);
    for (auto const subKey : mFilledSubchunks) {
        repaintSubchunkKeyFor(player, subKey);
    }
}

void ProjectionSession::scheduleFilledCorrection(::Player& player) {
    if (!acceptsViewer(player) || mShownIndices.empty() || !mViewers.contains(player.getRealName())) {
        return;
    }
    ::ll::thread::ServerThreadExecutor::getDefault().executeAfter(
        [id = mId, generation = mDisplayGeneration, name = player.getRealName()]() {
            auto* session = ProjectionManager::getInstance().find(id);
            auto level = ::ll::service::getLevel();
            if (session == nullptr || session->mDisplayGeneration != generation || !level) {
                return;
            }
            level->forEachPlayer([&](::Player& viewer) {
                if (viewer.getRealName() != name) {
                    return true;
                }
                session->correctAfterPlacement(viewer);
                return false;
            });
        },
        kFilledCorrectionDelay
    );
}

void ProjectionSession::repaintOne(std::int32_t x, std::int32_t y, std::int32_t z) {
    ::ll::thread::ServerThreadExecutor::getDefault().executeAfter(
        [id = mId, generation = mDisplayGeneration, x, y, z]() {
            auto* session = ProjectionManager::getInstance().find(id);
            if (session != nullptr && session->mDisplayGeneration == generation) {
                session->sendRepaint(x, y, z);
            }
        },
        kBreakRepaintDelay
    );
}

void ProjectionSession::sendRepaint(std::int32_t x, std::int32_t y, std::int32_t z) {
    if (!mActive || !isShownY(y)) {
        return;
    }
    auto const it = mIndex.find(packKey(x, y, z));
    auto level = ::ll::service::getLevel();
    if (it == mIndex.end() || !level) {
        return;
    }
    std::span const cell{&it->second, 1};
    level->forEachPlayer([&](::Player& player) {
        if (acceptsViewer(player) && mViewers.contains(player.getRealName())) {
            sendChanges(player, ghostChanges(player.getDimensionBlockSource(), cell));
        }
        return true;
    });
    ++mStats.repaints;
}

} // namespace litematicabe::ghost
