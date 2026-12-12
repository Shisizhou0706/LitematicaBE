#pragma once

#include "mc/world/level/BlockChangedEventTarget.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ChunkBlockPos.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockChangeContext.h"
#include "mc/world/level/chunk/LevelChunk.h"

#include <utility>

namespace litematicabe::ghost::detail {

// 与 Probe 相同：只同步客户端，不在逐格写入期间主动通知邻居。
inline constexpr int kNotifyClients = 2;
inline constexpr unsigned int kPrimaryLayer = 0;

struct CellWrite {
    bool primaryOk{};
    bool primaryMismatch{};
    bool extraOk{true};
};

using PrimaryMatch = bool (*)(::Block const&, ::Block const&);

inline bool exactPrimaryMatch(::Block const& current, ::Block const& desired) { return current == desired; }

inline void restorePermutation(
    ::BlockSource& source, ::BlockPos const& pos, ::Block const& desired, PrimaryMatch matches
) {
    auto* const chunk = source.getChunkAt(pos);
    if (!chunk) return;
    auto const& landed = source.getBlock(pos);
    if (matches(landed, desired) || landed.getTypeName() != desired.getTypeName()) return;
    // 仅修复正常写入后同类型的排列漂移，不绕过失败写入或强塞别的类型。
    chunk->setBlockSimple(::ChunkBlockPos{pos, source.getMinHeight()}, desired);
    source.fireBlockChanged(pos, kPrimaryLayer, desired, landed, kNotifyClients,
                            ::BlockChangedEventTarget::SelfBlock, nullptr, nullptr);
}

[[nodiscard]] inline CellWrite writeCell(
    ::BlockSource& source,
    ::BlockPos const& pos,
    ::Block const& desired,
    ::Block const* extra,
    PrimaryMatch matches = exactPrimaryMatch
) {
    if (!source.getChunkAt(pos)) return {};

    auto const& old = source.getBlock(pos);
    bool const prefill = extra && old.isAir() && desired.getTypeName() == "minecraft:bubble_column";
    auto const* previousExtra = prefill ? &source.getExtraBlock(pos) : nullptr;
    if (previousExtra && *previousExtra != *extra) source.setExtraBlock(pos, *extra, kNotifyClients);

    // 生产覆盖时保留已有的兼容方块实体；无实体时走 Probe 的原生写入路径。
    bool const accepted = matches(old, desired) || (std::as_const(source).getBlockEntity(pos)
        ? source.setBlockAndRetainCompatibleBlockActor(pos, desired, kNotifyClients)
        : source.setBlock(pos, desired, kNotifyClients, nullptr, ::BlockChangeContext{}));
    if (accepted) restorePermutation(source, pos, desired, matches);
    if (!accepted || !matches(source.getBlock(pos), desired)) {
        if (previousExtra && source.getBlock(pos).isAir() && source.getExtraBlock(pos) == *extra
            && *previousExtra != *extra) {
            source.setExtraBlock(pos, *previousExtra, kNotifyClients);
        }
        return {false, accepted};
    }

    // 未声明附加层时不主动清理它；带附加层时必须双层回读。
    if (extra && source.getExtraBlock(pos) != *extra) source.setExtraBlock(pos, *extra, kNotifyClients);
    bool const primaryMatches = matches(source.getBlock(pos), desired);
    return {primaryMatches, !primaryMatches, !extra || source.getExtraBlock(pos) == *extra};
}

} // namespace litematicabe::ghost::detail
