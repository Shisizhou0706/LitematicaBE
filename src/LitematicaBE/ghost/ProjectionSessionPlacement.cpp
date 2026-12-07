#include "LitematicaBE/ghost/ProjectionSession.h"

#include "LitematicaBE/ghost/BlockHook.h"
#include "LitematicaBE/ghost/BulkPlacementLayers.h"
#include "LitematicaBE/ghost/CellWrite.h"
#include "LitematicaBE/ghost/ProjectionLimits.h"
#include "LitematicaBE/mapping/PlaceResolve.h"

#include "ll/api/service/Bedrock.h"

#include "mc/server/commands/CommandOutput.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ChunkPos.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/chunk/ChunkSource.h"
#include "mc/world/level/dimension/Dimension.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace litematicabe::ghost {

ProjectionSession::PlaceResult ProjectionSession::place(
    ::CommandOutput&    output,
    ::Player*           player,
    std::int32_t        from,
    std::int32_t        to,
    PlaceOptions const& options
) {
    PlaceResult result;

    if (!mActive) {
        output.error("没有活动会话：先 /lit load <file> [x y z]");
        return result;
    }

    auto level = ::ll::service::getLevel();
    if (!level) {
        output.error("当前没有加载的世界");
        return result;
    }

    auto const low  = std::min(from, to);
    auto const high = std::max(from, to);

    // 优先从玩家取得 BlockSource，空服时回退到运行时捕获结果和已加载区域。
    ::BlockSource* sourcePtr = nullptr;
    std::string    sourceHow;

    if (player && static_cast<std::int32_t>(player->getDimensionId()) != mDimension) {
        output.error("请在投影所在维度放置");
        return result;
    }
    auto contextPlayer = player;
    if (contextPlayer == nullptr) {
        level->forEachPlayer([&](::Player& candidate) {
            if (static_cast<std::int32_t>(candidate.getDimensionId()) != mDimension) return true;
            contextPlayer = &candidate;
            return false;
        });
    }
    if (contextPlayer != nullptr) {
        sourcePtr = &contextPlayer->getDimensionBlockSource();
        sourceHow = "玩家 " + contextPlayer->getRealName();
    }
    if (sourcePtr == nullptr) {
        sourcePtr = capturedBlockSource();
        if (sourcePtr && static_cast<std::int32_t>(sourcePtr->getDimensionId()) != mDimension) sourcePtr = nullptr;
        if (sourcePtr) sourceHow = "运行时捕获";
    }
    if (sourcePtr == nullptr) {
        if (auto dimension = level->getDimension(::DimensionType{mDimension}).lock()) {
            sourcePtr = &dimension->getBlockSourceFromMainChunkSource();
            sourceHow = "投影维度 " + std::to_string(mDimension);
        }
    }
    if (sourcePtr == nullptr) {
        auto& regions = *level->mRegions;
        if (!regions.empty() && regions.size() < 64) {
            for (auto* region : regions) {
                if (region && static_cast<std::int32_t>(region->getDimensionId()) == mDimension) {
                    sourcePtr = region;
                    sourceHow = "已加载 region";
                    break;
                }
            }
        }
    }
    if (sourcePtr == nullptr && !options.dryRun) {
        output.error(
            "拿不到 BlockSource：控制台执行需要至少一名玩家在线（或在游戏里执行 /lit place）"
        );
        return result;
    }

    // 写入真方块前先收回虚影，避免客户端仍显示旧状态。
    if (!options.dryRun && options.clearGhost && !mShownIndices.empty()) {
        clear(output, contextPlayer);
    }

    // 先放下层，给依附方块提供支撑。
    std::vector<std::uint32_t> order;
    order.reserve(mBlocks.size());
    for (std::uint32_t i = 0; i < mBlocks.size(); ++i) {
        auto const& entry = mBlocks[i];
        if (entry.y < low || entry.y > high) {
            continue;
        }
        order.push_back(i);
    }
    if (order.empty()) {
        output.error("层 {}~{} 没有方块", low, high);
        return result;
    }
    std::sort(order.begin(), order.end(), [this](std::uint32_t a, std::uint32_t b) {
        auto const& left  = mBlocks[a];
        auto const& right = mBlocks[b];
        if (left.y != right.y) {
            return left.y < right.y;
        }
        if (left.x != right.x) {
            return left.x < right.x;
        }
        return left.z < right.z;
    });

    auto const placeCap = options.maxBlocks != 0 ? options.maxBlocks : limits::options().maxPlaceBlocks;
    auto const limit    = std::min(order.size(), placeCap);
    auto&      placer   = mapping::PlaceResolve::getInstance();

    // BDS 无法写入未加载区块，先加载投影覆盖的区块。
    ::ChunkSource* chunkSource = nullptr;
    if (sourcePtr != nullptr && !options.dryRun) {
        chunkSource = &sourcePtr->getChunkSource();
    }
    if (chunkSource != nullptr && limit > 0) {
        std::int32_t firstCx = mBlocks[order[0]].x >> 4;
        std::int32_t lastCx  = firstCx;
        std::int32_t firstCz = mBlocks[order[0]].z >> 4;
        std::int32_t lastCz  = firstCz;
        for (std::size_t k = 0; k < limit; ++k) {
            auto const& entry = mBlocks[order[k]];
            auto const  cx    = entry.x >> 4;
            auto const  cz    = entry.z >> 4;
            firstCx           = std::min(firstCx, cx);
            lastCx            = std::max(lastCx, cx);
            firstCz           = std::min(firstCz, cz);
            lastCz            = std::max(lastCz, cz);
        }
        for (auto cx = firstCx; cx <= lastCx; ++cx) {
            for (auto cz = firstCz; cz <= lastCz; ++cz) {
                auto chunk = chunkSource->$getOrLoadChunk(
                    ::ChunkPos{cx, cz},
                    ::ChunkSource::LoadMode::None,
                    false
                );
                if (chunk) {
                    ++result.loadedChunks;
                } else {
                    ++result.failedChunks;
                }
            }
        }
    }

    struct ReadbackSample {
        ::BlockPos pos;
        bulk::LayerHashes target;
    };
    constexpr std::size_t kReadbackSamples = 3;
    std::vector<ReadbackSample> samples;
    samples.reserve(kReadbackSamples);
    bool sampledExtra = false;
    std::size_t extraReady = 0;
    std::size_t extraUnresolved = 0;
    std::size_t extraFailed = 0;
    std::vector<std::optional<::Block const*>> extraBlocks(mExtraPalette.size());

    auto const started = std::chrono::steady_clock::now();
    auto const& placement = placementPalette();

    for (std::size_t k = 0; k < limit; ++k) {
        auto const& entry = mBlocks[order[k]];
        auto const& stateText = mPalette[entry.paletteId];
        auto const& resolved = placement[entry.paletteId];

        if (resolved.block == nullptr) {
            ++result.unresolved;
            if (result.firstUnresolved.empty()) {
                result.firstUnresolved = stateText;
            }
            if (options.dryRun && result.unresolvedSamples.size() < 8) {
                result.unresolvedSamples.push_back(
                    stateText + "  ⇒  " + resolved.failure
                );
            }
            continue;
        }
        if (!resolved.stateApplied) {
            ++result.stateIgnored;
            if (options.dryRun && result.ignoredSamples.size() < 6
                && std::find(
                       result.ignoredSamples.begin(),
                       result.ignoredSamples.end(),
                       stateText
                   )
                       == result.ignoredSamples.end()) {
                result.ignoredSamples.push_back(stateText + "  ⇒  " + resolved.sample);
            }
        }
        switch (resolved.precision) {
        case mapping::PlaceResolve::Precision::Exact:
            ++result.exact;
            break;
        case mapping::PlaceResolve::Precision::Mapped:
            ++result.mapped;
            break;
        case mapping::PlaceResolve::Precision::Default:
            ++result.defaulted;
            break;
        case mapping::PlaceResolve::Precision::Failed:
            break;
        }

        ::Block const* extraBlock = nullptr;
        if (entry.extraPaletteId != 0) {
            auto const& extraState = mExtraPalette[entry.extraPaletteId];
            auto& cached = extraBlocks[entry.extraPaletteId];
            if (!cached) cached = placer.resolve(extraState, true).block;
            extraBlock = *cached;
            if (!extraBlock) {
                ++extraUnresolved;
                ++result.unresolved;
                if (result.firstUnresolved.empty()) result.firstUnresolved = "附加层 " + extraState;
                if (options.dryRun && result.unresolvedSamples.size() < 8) {
                    result.unresolvedSamples.push_back("附加层 " + extraState);
                }
                continue;
            }
            ++extraReady;
        }

        if (options.dryRun) {
            ++result.placed; // 干跑：把「能放」记在 placed 上
            continue;
        }

        ::BlockPos const pos{entry.x, entry.y, entry.z};
        if (pos.y < sourcePtr->getMinHeight() || pos.y >= sourcePtr->getMaxHeight()) {
            ++result.failed;
            continue;
        }
        bool retried = false;
        if (!sourcePtr->getChunkAt(pos) && chunkSource) {
            (void)chunkSource->$getOrLoadChunk(::ChunkPos{pos}, ::ChunkSource::LoadMode::None, false);
            retried = true;
        }
        if (!sourcePtr->getChunkAt(pos)) {
            ++result.failed;
            continue;
        }
        if (!options.overwrite && (!sourcePtr->getBlock(pos).isAir() || !sourcePtr->getExtraBlock(pos).isAir())) {
            ++result.skipped;
            continue;
        }
        auto const report = detail::writeCell(*sourcePtr, pos, *resolved.block, extraBlock);
        if (!report.primaryOk || !report.extraOk) {
            if (report.primaryMismatch) ++result.mismatched;
            if (!report.extraOk) ++extraFailed;
            ++result.failed;
            continue;
        }

        bulk::LayerHashes target{resolved.block->mSerializationIdHash, std::nullopt};
        if (extraBlock) target.extra = static_cast<std::uint64_t>(extraBlock->mSerializationIdHash);
        if (retried) ++result.retried;
        ++result.placed;
        if (samples.size() < kReadbackSamples) {
            samples.push_back({pos, target});
        } else if (target.extra && !sampledExtra) {
            samples.back() = {pos, target}; // 至少抽查一个带附加层的格子
        }
        sampledExtra = sampledExtra || target.extra.has_value();
    }

    result.pending = order.size() - limit;

    auto const ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - started
    )
                        .count();

    if (options.dryRun) {
        output.success(
            "§b[试算]§r {}：层 {}~{} → 可放置 {} 格 / 解析失败 {} 格，耗时 {} ms",
            mFile,
            low,
            high,
            result.placed,
            result.unresolved,
            ms
        );
        output.success(
            "    精度：原样 {} / 改名 {} / 仅默认状态 {}",
            result.exact,
            result.mapped,
            result.defaulted
        );
        if (extraReady != 0 || extraUnresolved != 0) {
            output.success("    附加层：可解析 {} 格 / 无法解析 {} 格（试算不写入）", extraReady, extraUnresolved);
        }
        if (result.stateIgnored > 0) {
            output.success(
                "    状态与默认相同 {} 格（含本来就等于默认值的方块；朝向请游戏内确认）",
                result.stateIgnored
            );
            for (std::size_t i = 0; i < result.ignoredSamples.size() && i < 3; ++i) {
                output.success("       {}", result.ignoredSamples[i]);
            }
        }

        for (auto const& sample : result.unresolvedSamples) {
            output.success("    失败例：{}", sample);
        }
        if (!mPalette.empty()) {
            output.success("    调色板：{} 项（去重后的方块状态）", mPalette.size());
        }
        return result;
    }

    output.success(
        "§b[放置]§r {}：层 {}~{}（{}）→ 写入 {} 格（跳过 {} 已有方块 / 解析失败 {} / 写入失败 {}），耗时 {} ms",
        mFile,
        low,
        high,
        sourceHow,
        result.placed,
        result.skipped,
        result.unresolved,
        result.failed,
        ms
    );
    output.success("    精度：原样 {} / 改名 {} / 仅默认状态 {}", result.exact, result.mapped, result.defaulted);
    if (!samples.empty() && sourcePtr != nullptr) {
        std::size_t matched = 0;
        for (auto const& sample : samples) {
            auto const readPrimary = [&]() {
                return static_cast<std::uint64_t>(sourcePtr->getBlock(sample.pos).mSerializationIdHash);
            };
            auto const readExtra = [&]() {
                return static_cast<std::uint64_t>(sourcePtr->getExtraBlock(sample.pos).mSerializationIdHash);
            };
            if (sample.target.matches(readPrimary, readExtra)) ++matched;
        }
        output.success("    收尾回读：{}/{} 格状态与目标一致", matched, samples.size());
    }
    if (result.loadedChunks > 0 || result.failedChunks > 0) {
        output.success("    区块：加载 {} 个 / 失败 {}", result.loadedChunks, result.failedChunks);
    }
    if (result.retried > 0) {
        output.success("    {} 格在重载区块后写成功", result.retried);
    }
    if (result.mismatched > 0) {
        output.error("    {} 格 setBlock 报成功但回读不一致（区块或 tick 竞争）", result.mismatched);
    }
    if (extraFailed != 0) {
        output.error("    {} 格附加层写入或双层回读失败（主层可能已写入）", extraFailed);
    }
    if (!result.firstUnresolved.empty()) {
        output.error("放不下的状态串示例：{}", result.firstUnresolved);
    }
    if (result.pending > 0) {
        output.error(
            "还有 {} 格超出单次上限 {}，用 /lit place <from> <to> 分层继续"
            "（上限改 config/projection.json 的 maxPlaceBlocks）",
            result.pending,
            placeCap
        );
    }
    return result;
}

} // namespace litematicabe::ghost
