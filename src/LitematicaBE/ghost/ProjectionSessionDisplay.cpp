#include "LitematicaBE/ghost/ProjectionSession.h"

#include "LitematicaBE/ghost/DispatchQueue.h"
#include "LitematicaBE/ghost/PacketSender.h"
#include "LitematicaBE/ghost/ProjectionManager.h"
#include "LitematicaBE/ghost/ShareSwitch.h"
#include "LitematicaBE/ghost/Wireframe.h"

#include "ll/api/service/Bedrock.h"

#include "mc/server/commands/CommandOutput.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"

#include <algorithm>
#include <utility>

namespace litematicabe::ghost {

ProjectionSession::ProjectionSession(std::uint32_t id, std::string label, std::int32_t dimension)
    : mId(id),
      mDimension(dimension),
      mLabel(std::move(label)) {}

void ProjectionSession::invalidateDisplay() {
    ++mDisplayGeneration;
    DispatchQueue::getInstance().dropSession(mId);
}

void ProjectionSession::setOwner(std::string owner) { mOwner = std::move(owner); }

bool ProjectionSession::privateMode() const {
    return !mOwner.empty() && !share::sharedFor(mOwner);
}

bool ProjectionSession::visibleTo(std::string const& playerName) const {
    return playerName == mOwner || !privateMode();
}

bool ProjectionSession::acceptsViewer(::Player& player) const {
    return static_cast<std::int32_t>(player.getDimensionId()) == mDimension && visibleTo(player.getRealName());
}

bool ProjectionSession::isShownY(std::int32_t y) const noexcept {
    return !mShownIndices.empty() && y >= mShown.from && y <= mShown.to;
}

std::vector<EncodedPacket> ProjectionSession::encodeRestoration(::Player& player) const {
    auto& source = player.getDimensionBlockSource();
    std::vector<HoloBlockChange> changes;
    changes.reserve(mShownIndices.size());
    for (auto const index : mShownIndices) {
        auto const& entry = mBlocks[index];
        auto const& block = source.getBlock(::BlockPos{entry.x, entry.y, entry.z});
        changes.push_back({entry.x, entry.y, entry.z, static_cast<std::uint32_t>(block.mNetworkId),
                           BatchEncoder::kUpdateFlags, 0, 0});
    }
    std::vector<EncodedPacket> packets;
    BatchEncoder::getInstance().encode(changes, packets);
    return packets;
}

std::size_t ProjectionSession::revokeFrom(::Player& player) {
    auto const name = player.getRealName();
    DispatchQueue::getInstance().dropViewer(mId, name);
    if (mViewers.erase(name) == 0 || mShownIndices.empty() ||
        static_cast<std::int32_t>(player.getDimensionId()) != mDimension) {
        return 0;
    }
    auto const packets = encodeRestoration(player);
    auto& sender = PacketSender::getInstance();
    for (auto const& packet : packets) {
        sender.send(player, packet.packetId, packet.body);
    }
    return packets.size();
}

std::size_t ProjectionSession::clear(::CommandOutput& output, ::Player* player) {
    invalidateDisplay();
    mWireframeHidden = true;
    Wireframe::getInstance().hide(mId);
    if (mShownIndices.empty()) {
        output.success("当前没有显示的层");
        return 0;
    }

    auto const cleared = mShownIndices.size();
    std::vector<EncodedPacket> packets;
    bool encoded = false;
    auto restoreViewer = [&](::Player& viewer) {
        if (static_cast<std::int32_t>(viewer.getDimensionId()) != mDimension ||
            mViewers.erase(viewer.getRealName()) == 0) {
            return true;
        }
        if (!encoded) {
            packets = encodeRestoration(viewer);
            encoded = true;
        }
        auto& sender = PacketSender::getInstance();
        for (auto const& packet : packets) {
            sender.send(viewer, packet.packetId, packet.body);
        }
        return true;
    };
    if (auto level = ::ll::service::getLevel(); level) {
        level->forEachPlayer(restoreViewer);
    } else if (player != nullptr) {
        restoreViewer(*player);
    }

    ++mStats.clears;
    mStats.clearedBlocks += cleared;
    mStats.sentPackets += packets.size();
    mShownIndices.clear();
    mShownPackets.clear();
    mViewers.clear();
    mShown = LayerRange{0, -1};
    output.success("已收回 {} 格（{} 包）", cleared, packets.size());
    return packets.size();
}

bool ProjectionSession::encodeLayers(
    ::CommandOutput& output,
    LayerRange range,
    std::vector<std::size_t>& indices,
    std::vector<EncodedPacket>& packets
) const {
    if (range.to < mBounds.from || range.from > mBounds.to) {
        output.error("层 {}~{} 超出投影范围 {}~{}", range.from, range.to, mBounds.from, mBounds.to);
        return false;
    }
    std::vector<HoloBlockChange> changes;
    for (std::size_t i = 0; i < mBlocks.size(); ++i) {
        auto const& entry = mBlocks[i];
        if (entry.hidden || entry.y < range.from || entry.y > range.to) {
            continue;
        }
        indices.push_back(i);
        changes.push_back({entry.x, entry.y, entry.z, entry.runtimeId, BatchEncoder::kUpdateFlags, 0, 0});
    }
    if (changes.empty()) {
        output.success("层 {}~{} 没有方块", range.from, range.to);
        return false;
    }
    if (BatchEncoder::getInstance().encode(changes, packets) == 0) {
        output.error("编码失败：批量通道不可用");
        return false;
    }
    return true;
}

void ProjectionSession::recordViewer(std::string const& name) {
    auto& keys = mViewers[name];
    keys.clear();
    keys.reserve(mShownIndices.size());
    for (auto const index : mShownIndices) {
        auto const& entry = mBlocks[index];
        keys.insert(packKey(entry.x, entry.y, entry.z));
    }
}

std::size_t ProjectionSession::publishLayers(std::vector<EncodedPacket> const& packets, std::size_t& players) {
    auto level = ::ll::service::getLevel();
    if (!level || packets.empty()) {
        return 0;
    }
    auto& sender = PacketSender::getInstance();
    auto& queue = DispatchQueue::getInstance();
    std::size_t sent = 0;
    level->forEachPlayer([&](::Player& player) {
        if (!acceptsViewer(player)) {
            return true;
        }
        ++players;
        auto const name = player.getRealName();
        recordViewer(name);
        // 首包立即显示，余包排队；补偿在最后一个包发出后做，避免又被旧缓存盖住。
        auto const& first = packets.front();
        if (sender.send(player, first.packetId, first.body)) {
            ++sent;
        }
        if (packets.size() > 1 && queue.enqueue(
                mId,
                mDimension,
                name,
                std::vector<EncodedPacket>(packets.begin() + 1, packets.end()),
                [id = mId, generation = mDisplayGeneration](::Player& recipient) {
                    auto* session = ProjectionManager::getInstance().find(id);
                    if (session != nullptr && session->mDisplayGeneration == generation) {
                        session->afterGhostPush(recipient);
                    }
                }
            ) != 0) {
            return true;
        }
        afterGhostPush(player);
        return true;
    });
    return sent;
}

std::size_t ProjectionSession::showLayers(
    ::CommandOutput& output,
    ::Player& player,
    std::int32_t from,
    std::int32_t to
) {
    if (!mActive) {
        output.error("没有活动会话：先 /lit load <file> [x y z]");
        return 0;
    }
    LayerRange const range{std::min(from, to), std::max(from, to)};
    std::vector<std::size_t> indices;
    std::vector<EncodedPacket> packets;
    if (!encodeLayers(output, range, indices, packets)) {
        return 0;
    }
    if (!::ll::service::getLevel()) {
        output.error("当前没有加载的世界");
        return 0;
    }
    if (!mShownIndices.empty()) {
        clear(output, player);
    } else {
        invalidateDisplay();
    }
    mShownIndices = std::move(indices);
    mShownPackets = std::move(packets);
    mShown = range;
    mWireframeHidden = false;
    mStats.sentPackets += mShownPackets.size();
    refreshWireframe();

    std::size_t players = 0;
    auto const sent = publishLayers(mShownPackets, players);
    auto const visibility = privateMode() ? "｜§e私有：只发给你自己§r" : "";
    if (players == 0) {
        output.success("§b[层就绪]§r 层 {}~{}：{} 格 → {} 包（当前没有可见玩家）{}",
                       range.from, range.to, mShownIndices.size(), mShownPackets.size(), visibility);
    } else {
        output.success("§b[层显示]§r 层 {}~{}：{} 格 → {} 包 × {} 名玩家（已发 {} 包）{}",
                       range.from, range.to, mShownIndices.size(), mShownPackets.size(), players, sent, visibility);
    }
    return mShownPackets.size();
}

std::size_t ProjectionSession::prepareLayers(::CommandOutput& output, std::int32_t from, std::int32_t to) {
    if (!mActive) {
        output.error("没有活动会话：先 /lit load <file> [x y z]");
        return 0;
    }
    LayerRange const range{std::min(from, to), std::max(from, to)};
    std::vector<std::size_t> indices;
    std::vector<EncodedPacket> packets;
    if (!encodeLayers(output, range, indices, packets)) {
        return 0;
    }
    if (!mShownIndices.empty()) {
        clear(output, nullptr);
    } else {
        invalidateDisplay();
    }
    mShownIndices = std::move(indices);
    mShownPackets = std::move(packets);
    mShown = range;
    mWireframeHidden = false;
    refreshWireframe();
    output.success("§b[层就绪]§r 层 {}~{}：{} 格 → {} 包（已缓存）",
                   range.from, range.to, mShownIndices.size(), mShownPackets.size());
    return mShownPackets.size();
}

void ProjectionSession::sendCachedTo(::Player& player) {
    if (mShownPackets.empty() || !acceptsViewer(player)) {
        return;
    }
    auto const name = player.getRealName();
    DispatchQueue::getInstance().dropViewer(mId, name);
    auto& sender = PacketSender::getInstance();
    for (auto const& packet : mShownPackets) {
        sender.send(player, packet.packetId, packet.body);
    }
    recordViewer(name);
    mStats.sentPackets += mShownPackets.size();
    ++mStats.resyncs;
    afterGhostPush(player);
}

void ProjectionSession::refreshWireframe() {
    auto& wireframe = Wireframe::getInstance();
    if (!mActive || mWireframeHidden || !wireframe.enabled() || mMinX > mMaxX || mMinZ > mMaxZ) {
        wireframe.hide(mId);
        return;
    }
    bool const haveShown = !mShownIndices.empty() && mShown.from <= mShown.to;
    auto const yFrom = haveShown ? mShown.from : mBounds.from;
    auto const yTo = haveShown ? mShown.to : mBounds.to;
    auto level = ::ll::service::getLevel();
    if (!level || yFrom > yTo) {
        wireframe.hide(mId);
        return;
    }
    std::vector<::Player*> viewers;
    level->forEachPlayer([&](::Player& player) {
        if (acceptsViewer(player)) {
            viewers.push_back(&player);
        }
        return true;
    });
    // 显示层用绿色，仅有投影范围时用黄色。
    wireframe.show(mId, mDimension, viewers,
                   static_cast<float>(mMinX), static_cast<float>(yFrom), static_cast<float>(mMinZ),
                   static_cast<float>(mMaxX) + 1.0f, static_cast<float>(yTo) + 1.0f,
                   static_cast<float>(mMaxZ) + 1.0f, haveShown ? 0.35f : 1.0f,
                   haveShown ? 0.95f : 0.85f, haveShown ? 0.45f : 0.20f, 1.0f);
}

ProjectionSession::MirrorInfo ProjectionSession::mirror() const {
    return {mViewers.size(), mShownIndices.size(), mShownPackets.size()};
}

} // namespace litematicabe::ghost
