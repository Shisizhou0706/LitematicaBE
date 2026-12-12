#include "LitematicaBE/ghost/ProjectionSession.h"

#include "LitematicaBE/core/schematic/LitematicFile.h"
#include "LitematicaBE/core/schematic/McstructureFile.h"
#include "LitematicaBE/core/schematic/OcclusionTable.h"
#include "LitematicaBE/core/util/TextEncoding.h"
#include "LitematicaBE/ghost/BlockHook.h"
#include "LitematicaBE/ghost/ProjectionLimits.h"
#include "LitematicaBE/ghost/SurfaceCull.h"
#include "LitematicaBE/mapping/BlockStateResolve.h"
#include "LitematicaBE/mapping/GhostMap.h"
#include "LitematicaBE/mapping/PlaceResolve.h"
#include "LitematicaBE/mapping/ProjectionMapping.h"
#include "LitematicaBE/ghost/Wireframe.h"
#include "LitematicaBE/mapping/BlockStateText.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/mod/Mod.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/event/player/PlayerDestroyBlockEvent.h"
#include "ll/api/event/world/BlockChangedEvent.h"
#include "ll/api/service/Bedrock.h"

#include "mc/server/commands/CommandOutput.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/DimensionManager.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ChunkPos.h"
#include "mc/world/level/chunk/ChunkSource.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/states/VanillaBlockStateTransformUtils.h"
#include "mc/world/level/dimension/Dimension.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace litematicabe::ghost {

namespace {

namespace util = litematicabe::util;



} // namespace

std::uint64_t ProjectionSession::packKey(std::int32_t x, std::int32_t y, std::int32_t z) noexcept {
    constexpr std::uint64_t kMask = 0x1FFFFF;
    auto const              ux    = static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) & kMask;
    auto const              uy    = static_cast<std::uint64_t>(static_cast<std::uint32_t>(y)) & kMask;
    auto const              uz    = static_cast<std::uint64_t>(static_cast<std::uint32_t>(z)) & kMask;
    return (ux << 42) | (uy << 21) | uz;
}

void ProjectionSession::unpackKey(std::uint64_t key, std::int32_t& x, std::int32_t& y, std::int32_t& z) noexcept {
    constexpr std::uint64_t kMask = 0x1FFFFF;
    auto const              sx    = static_cast<std::uint32_t>((key >> 42) & kMask);
    auto const              sy    = static_cast<std::uint32_t>((key >> 21) & kMask);
    auto const              sz    = static_cast<std::uint32_t>(key & kMask);
    x = static_cast<std::int32_t>(sx >= 0x100000 ? static_cast<std::int64_t>(sx) - 0x200000 : sx);
    y = static_cast<std::int32_t>(sy >= 0x100000 ? static_cast<std::int64_t>(sy) - 0x200000 : sy);
    z = static_cast<std::int32_t>(sz >= 0x100000 ? static_cast<std::int64_t>(sz) - 0x200000 : sz);
}

bool ProjectionSession::contains(std::int32_t x, std::int32_t y, std::int32_t z) const {
    if (!mActive) {
        return false;
    }
    return mIndex.find(packKey(x, y, z)) != mIndex.end();
}

ProjectionSession::Entry const*
ProjectionSession::findCell(std::int32_t x, std::int32_t y, std::int32_t z) const {
    if (!mActive) return nullptr;
    // 先检查包围盒，让投影外的放置跳过哈希查询。
    if (x < mMinX || x > mMaxX || z < mMinZ || z > mMaxZ || y < mBounds.from || y > mBounds.to) {
        return nullptr;
    }
    auto const it = mIndex.find(packKey(x, y, z));
    return it == mIndex.end() ? nullptr : &mBlocks[it->second];
}

bool ProjectionSession::targetCell(
    std::int32_t x, std::int32_t y, std::int32_t z, ::Block const*& out, bool shownOnly
) const {
    auto const* entry = findCell(x, y, z);
    if (shownOnly && entry && (entry->hidden || !isShownY(y))) entry = nullptr;
    out = entry ? assistTargetBlock(*entry) : nullptr;
    return entry != nullptr;
}

::Block const* ProjectionSession::assistTargetBlock(Entry const& entry) const {
    auto const& palette = placementPalette();
    if (entry.paletteId >= palette.size()) return nullptr;

    auto const& overrides = mRotation == 0 ? mAssistPlacementOverrides : mRotatedAssistPlacementOverrides;
    if (auto const it = overrides.find(entry.paletteId); it != overrides.end()) return it->second;

    // 含液体的炼药锅可能在严格解析时失败，因此按原始方块名取空锅。
    auto name = mapping::stateNameOf(mPalette[entry.paletteId]);
    if (name.starts_with("minecraft:")) name.remove_prefix(std::string_view{"minecraft:"}.size());
    if (name == "cauldron" || name == "water_cauldron" || name == "lava_cauldron" || name == "powder_snow_cauldron") {
        return mapping::PlaceResolve::getInstance()
            .resolve("minecraft:cauldron[cauldron_liquid=water,fill_level=0]", true).block;
    }
    return palette[entry.paletteId].block;
}

std::size_t ProjectionSession::rotate(::CommandOutput& output, ::Player* player) {
    if (!mActive) {
        output.error("没有活动会话：先 /lit load <file> [x y z]");
        return 0;
    }

    constexpr int kQuarterTurn = 90;
    constexpr int kFullTurn = 360;
    auto const nextRotation = (mRotation + kQuarterTurn) % kFullTurn;
    auto const turns = static_cast<unsigned>(nextRotation / kQuarterTurn);
    std::vector<std::optional<std::uint32_t>> rotatedIds(mProjectionPalette.size());
    auto& resolver = mapping::BlockStateResolve::getInstance();
    // 只验证实际显示的调色板项，内部剔除的项不影响旋转。
    for (auto const& entry : mBlocks) {
        if (entry.hidden) continue;
        auto& id = rotatedIds[entry.projectionPaletteId];
        if (id) continue;
        auto const& state = mPalette[entry.paletteId];
        auto const ghost = mapping::projectionState(mProjectionPalette[entry.projectionPaletteId], turns);
        std::uint32_t runtimeId{};
        if (ghost.empty() || !resolver.resolve(ghost, runtimeId)) {
            output.error("无法旋转到 {}°：{} 未找到投影变体 {}，已保留原投影", nextRotation, state, ghost);
            return 0;
        }
        id = runtimeId;
    }

    // 每次从原始调色板旋转，包括当前隐藏的方块。
    std::vector<mapping::PlaceResolve::Result> rotatedPlacement;
    decltype(mAssistPlacementOverrides) rotatedAssistPlacement;
    if (turns != 0) {
        rotatedPlacement = mPlacementPalette;
        for (auto& entry : rotatedPlacement) {
            if (!entry.block) continue;
            entry.block = ::VanillaBlockStateTransformUtils::transformBlock(
                *entry.block, static_cast<::Rotation>(turns), ::Mirror::None
            );
            if (!entry.block) {
                output.error("无法旋转到 {}°：{} 没有可用的真实方块排列，已保留原投影", nextRotation, entry.sample);
                return 0;
            }
        }
        rotatedAssistPlacement = mAssistPlacementOverrides;
        for (auto& [id, block] : rotatedAssistPlacement) {
            if (!block) continue;
            block = ::VanillaBlockStateTransformUtils::transformBlock(
                *block, static_cast<::Rotation>(turns), ::Mirror::None
            );
            if (!block) {
                output.error("无法旋转到 {}°：{} 没有可用的辅助放置排列，已保留原投影", nextRotation, mPalette[id]);
                return 0;
            }
        }
    }

    auto const wasShown = !mShownIndices.empty();
    auto const [from, to] = mShown;
    if (wasShown) clear(output, player);
    else invalidateDisplay();

    mRotatedPlacementPalette = std::move(rotatedPlacement);
    mRotatedAssistPlacementOverrides = std::move(rotatedAssistPlacement);
    mRotation = nextRotation;
    for (auto& entry : mBlocks) {
        if (!entry.hidden) entry.runtimeId = *rotatedIds[entry.projectionPaletteId];
        std::int32_t nx = 0;
        std::int32_t nz = 0;
        switch (mRotation) {
        case 90:
            nx = mFootprintD - 1 - entry.odz;
            nz = entry.odx;
            break;
        case 180:
            nx = mFootprintW - 1 - entry.odx;
            nz = mFootprintD - 1 - entry.odz;
            break;
        case 270:
            nx = entry.odz;
            nz = mFootprintW - 1 - entry.odx;
            break;
        case 0:
        default:
            nx = entry.odx;
            nz = entry.odz;
            break;
        }
        entry.x = mBaseX + nx;
        entry.z = mBaseZ + nz;
    }

    mIndex.clear();
    mIndex.reserve(mBlocks.size() * 2);
    for (std::uint32_t i = 0; i < mBlocks.size(); ++i) {
        mIndex.emplace(packKey(mBlocks[i].x, mBlocks[i].y, mBlocks[i].z), i);
    }

    mSubchunkCells.clear();
    for (std::uint32_t i = 0; i < mBlocks.size(); ++i) {
        auto const& e = mBlocks[i];
        mSubchunkCells[packKey(e.x >> 4, e.y >> 4, e.z >> 4)].push_back(i);
    }

    // 真方块不会随投影旋转，已填充记录必须清空。
    mFilledCells.clear();
    mFilledSubchunks.clear();
    mBrokenAt.clear();

    mViewers.clear();

    std::int32_t minX = INT32_MAX;
    std::int32_t maxX = INT32_MIN;
    std::int32_t minZ = INT32_MAX;
    std::int32_t maxZ = INT32_MIN;
    for (auto const& entry : mBlocks) {
        minX = std::min(minX, entry.x);
        maxX = std::max(maxX, entry.x);
        minZ = std::min(minZ, entry.z);
        maxZ = std::max(maxZ, entry.z);
    }
    mMinX = minX;
    mMaxX = maxX;
    mMinZ = minZ;
    mMaxZ = maxZ;

    output.success(
        "§b[旋转]§r 当前 {}°，占用 X {}~{}（{}）/ Z {}~{}（{}）",
        mRotation,
        minX,
        maxX,
        maxX - minX + 1,
        minZ,
        maxZ,
        maxZ - minZ + 1
    );

    if (!wasShown) {
        output.success("已旋转到 {}°（当前没有显示层；/lit layer <from> [to] 后再看）", mRotation);
        return 0;
    }
    if (player != nullptr) {
        return showLayers(output, *player, from, to);
    }
    return prepareLayers(output, from, to);
}


std::string ProjectionSession::materialDescriptionId(core::report::MaterialCount const& item) const {
    if (item.paletteId >= mPlacementPalette.size()) {
        return {};
    }
    auto const& placement = mPlacementPalette[item.paletteId];
    if (placement.block == nullptr
        || (placement.precision == mapping::PlaceResolve::Precision::Default && !item.variant.empty())) {
        return {};
    }
    return placement.block->getDescriptionId();
}

core::report::MaterialReport ProjectionSession::materials() const {
    std::vector<std::uint32_t> paletteIds;
    paletteIds.reserve(mBlocks.size());
    for (auto const& entry : mBlocks) {
        paletteIds.push_back(entry.paletteId);
    }

    // 复用加载时的解析结果，标记材料中无法放置的方块。
    std::vector<bool> placeable;
    if (!mPlacementPalette.empty()) {
        placeable.reserve(mPlacementPalette.size());
        for (auto const& placement : mPlacementPalette) {
            placeable.push_back(placement.block != nullptr);
        }
    }

    return core::report::countMaterials(mPalette, paletteIds, placeable.empty() ? nullptr : &placeable);
}

} // namespace litematicabe::ghost
