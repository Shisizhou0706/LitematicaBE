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
        ::BlockPos const pos{entry.x, entry.y, entry.z};
        if (!source.getChunkAt(pos)) {
            continue;
        }
        auto const& block = source.getBlock(pos);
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
    mShownBatchEnds.clear();
    mViewers.clear();
    mShown = LayerRange{0, -1};
    output.success("已收回 {} 格（{} 包）", cleared, packets.size());
    return packets.size();
}

bool ProjectionSession::setDisplayLayers(::CommandOutput& output, ::Player* player, LayerRange range) {
    if (!mActive) {
        output.error("没有活动会话：先加载一个投影");
        return false;
    }
    if (range.to < mBounds.from || range.from > mBounds.to) {
        output.error("层 {}~{} 超出投影范围 {}~{}", range.from, range.to, mBounds.from, mBounds.to);
        return false;
    }
    std::vector<std::uint32_t> indices;
    std::vector<std::size_t> batchEnds;
    for (auto const& [key, cells] : mSubchunkCells) {
        auto batchStart = indices.size();
        for (auto const index : cells) {
            auto const& entry = mBlocks[index];
            if (entry.hidden || entry.y < range.from || entry.y > range.to) {
                continue;
            }
            indices.push_back(index);
            if (indices.size() - batchStart == BatchEncoder::kMaxChangesPerPacket) {
                batchEnds.push_back(indices.size());
                batchStart = indices.size();
            }
        }
        if (indices.size() != batchStart) {
            batchEnds.push_back(indices.size());
        }
    }
    if (indices.empty()) {
        output.success("层 {}~{} 没有方块", range.from, range.to);
        return false;
    }
    if (BatchEncoder::getInstance().packetId() == 0) {
        output.error("编码失败：批量通道不可用");
        return false;
    }
    if (!mShownIndices.empty()) {
        clear(output, player);
    } else {
        invalidateDisplay();
    }
    mShownIndices = std::move(indices);
    mShownBatchEnds = std::move(batchEnds);
    mShown = range;
    mLastShown = range;
    mWireframeHidden = false;
    refreshWireframe();
    return true;
}

std::size_t ProjectionSession::sendLayersTo(::Player& player) {
    if (mShownBatchEnds.empty() || !acceptsViewer(player)) {
        return 0;
    }
    auto const name = player.getRealName();
    mViewers.insert(name);
    auto& queue = DispatchQueue::getInstance();
    queue.dropViewer(mId, name);
    using BatchResult = DispatchQueue::BatchResult;
    auto sendBatch = [id = mId, generation = mDisplayGeneration](::Player& recipient, std::size_t batch) {
        auto* session = ProjectionManager::getInstance().find(id);
        if (session == nullptr || session->mDisplayGeneration != generation || !session->acceptsViewer(recipient)) {
            return BatchResult::Failed;
        }
        auto const start = batch == 0 ? 0 : session->mShownBatchEnds[batch - 1];
        auto const count = session->mShownBatchEnds[batch] - start;
        auto const changes = session->ghostChanges(recipient.getDimensionBlockSource(),
                                                   std::span(session->mShownIndices).subspan(start, count));
        if (changes.empty()) {
            return BatchResult::Skipped;
        }
        auto& encoder = BatchEncoder::getInstance();
        std::vector<EncodedPacket> packets;
        if (encoder.encode(changes, packets) == 0) {
            return BatchResult::Failed;
        }
        auto const& packet = packets.front();
        if (!PacketSender::getInstance().send(recipient, packet.packetId, packet.body)) {
            return BatchResult::Failed;
        }
        ++session->mStats.sentPackets;
        return BatchResult::Sent;
    };
    auto const first = sendBatch(player, 0);
    if (first == BatchResult::Failed) {
        return 0;
    }
    std::size_t sent = first == BatchResult::Sent;
    auto const remaining = mShownBatchEnds.size() - 1;
    if (remaining != 0 && queue.enqueue(mId, mDimension, name, remaining,
            [sendBatch](::Player& recipient, std::size_t batch) { return sendBatch(recipient, batch + 1); }) == 0) {
        for (std::size_t batch = 1; batch < mShownBatchEnds.size(); ++batch) {
            auto const result = sendBatch(player, batch);
            if (result == BatchResult::Failed) {
                break;
            }
            sent += result == BatchResult::Sent;
        }
    }
    return sent;
}

std::size_t ProjectionSession::showLayers(
    ::CommandOutput& output,
    ::Player& player,
    std::int32_t from,
    std::int32_t to
) {
    auto level = ::ll::service::getLevel();
    if (!level) {
        output.error("当前没有加载的世界");
        return 0;
    }
    LayerRange const range{std::min(from, to), std::max(from, to)};
    if (!setDisplayLayers(output, &player, range)) {
        return 0;
    }
    std::size_t players = 0;
    std::size_t sent = 0;
    level->forEachPlayer([&](::Player& viewer) {
        if (acceptsViewer(viewer)) {
            ++players;
            sent += sendLayersTo(viewer);
        }
        return true;
    });
    auto const visibility = privateMode() ? "｜§e私有：只发给自己§r" : "";
    if (players == 0) {
        output.success("§b[层就绪]§r 层 {}~{}：{} 个投影格，{} 批（当前没有可见玩家）{}",
                       range.from, range.to, mShownIndices.size(), mShownBatchEnds.size(), visibility);
    } else {
        output.success("§b[层显示]§r 层 {}~{}：{} 个投影格，{} 批 × {} 名玩家（本次立即发出 {} 包）{}",
                       range.from, range.to, mShownIndices.size(), mShownBatchEnds.size(), players, sent, visibility);
    }
    return mShownBatchEnds.size();
}

std::size_t ProjectionSession::prepareLayers(::CommandOutput& output, std::int32_t from, std::int32_t to) {
    LayerRange const range{std::min(from, to), std::max(from, to)};
    if (!setDisplayLayers(output, nullptr, range)) {
        return 0;
    }
    output.success("§b[层就绪]§r 层 {}~{}：{} 个投影格，{} 批（待发送）",
                   range.from, range.to, mShownIndices.size(), mShownBatchEnds.size());
    return mShownBatchEnds.size();
}

void ProjectionSession::reloadDisplay(::CommandOutput& output, ::Player& player) {
    if (!acceptsViewer(player)) {
        output.error("当前玩家无法在此维度查看这份投影");
        return;
    }
    if (mShownBatchEnds.empty()) {
        auto const range = mLastShown.value_or(mBounds);
        showLayers(output, player, range.from, range.to);
        return;
    }
    sendCachedTo(player);
    output.success("已启动 #{} {} 的当前显示层重发", mId, mLabel);
}

void ProjectionSession::sendCachedTo(::Player& player) {
    if (mShownBatchEnds.empty() || !acceptsViewer(player)) {
        return;
    }
    sendLayersTo(player);
    ++mStats.resyncs;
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
    return {mViewers.size(), mShownIndices.size(), mShownBatchEnds.size()};
}

} // namespace litematicabe::ghost
