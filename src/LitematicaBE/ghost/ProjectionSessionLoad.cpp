#include "LitematicaBE/ghost/ProjectionSession.h"

#include "LitematicaBE/core/schematic/LitematicFile.h"
#include "LitematicaBE/core/schematic/McstructureFile.h"
#include "LitematicaBE/core/schematic/OcclusionTable.h"
#include "LitematicaBE/core/util/TextEncoding.h"
#include "LitematicaBE/ghost/BulkPlacementLayers.h"
#include "LitematicaBE/ghost/ProjectionLimits.h"
#include "LitematicaBE/ghost/SurfaceCull.h"
#include "LitematicaBE/mapping/BlockStateResolve.h"
#include "LitematicaBE/mapping/GhostMap.h"
#include "LitematicaBE/mapping/PlaceResolve.h"
#include "LitematicaBE/mapping/ProjectionMapping.h"
#include "mc/server/commands/CommandOutput.h"

#include <algorithm>
#include <cctype>

namespace litematicabe::ghost {
namespace {
std::string toUtf8String(std::filesystem::path const& path) { return litematicabe::util::toUtf8(path); }
}

bool ProjectionSession::begin(
    ::CommandOutput&            output,
    std::filesystem::path const& file,
    int                         baseX,
    int                         baseY,
    int                         baseZ
) {
    auto& map     = mapping::GhostMap::getInstance();
    auto& states  = mapping::BlockStateResolve::getInstance();

    if (!map.ensureLoaded()) {
        output.error("虚影模型表未加载：{}；仍会读取放置目标", map.lastError());
    }

    auto const path = file;

    std::string ext = toUtf8String(path.extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    bool const isMcstructure = ext == ".mcstructure";

    std::vector<PendingBlock> pending;
    pending.reserve(4096);

    std::size_t idFailures = 0;
    std::string firstBadId;
    bool        overflow = false;
    struct PaletteCell {
        std::uint32_t runtimeId{};
        std::uint32_t paletteId{};
        std::uint32_t javaExtraPaletteId{};
        bool occludes{};
        bool valid{};
    };
    std::unordered_map<std::string, PaletteCell> projectionIds;
    std::vector<std::optional<PaletteCell>> filePalette;
    std::vector<std::string> palette;
    std::vector<std::string> extraPalette(1); // 0 = 不写附加层
    if (!isMcstructure) extraPalette.emplace_back(bulk::kSourceWater);
    auto& occlusion = core::schematic::OcclusionTable::getInstance();
    auto const collectCap = limits::options().maxLoadBlocks;

    auto pushBlock = [&](std::int32_t wx, std::int32_t wy, std::int32_t wz,
                         core::schematic::BlockRef const& ref, std::string_view sourceName,
                         std::uint32_t nativeExtraId = 0) {
        if (pending.size() >= collectCap) {
            overflow = true;
            return false;
        }
        auto& cell = filePalette[ref.paletteIndex];
        if (!cell) {
            static mapping::StatePairs const emptyProperties;
            auto const& properties = ref.properties ? *ref.properties : emptyProperties;
            auto source = mapping::buildStateText(sourceName, properties);
            auto [it, inserted] = projectionIds.try_emplace(source);
            auto& resolved = it->second;
            if (inserted) {
                auto const model = mapping::projectionState(sourceName, properties, isMcstructure, 0);
                resolved.valid = states.resolve(model, resolved.runtimeId);
                resolved.paletteId = static_cast<std::uint32_t>(palette.size());
                resolved.occludes = resolved.valid && occlusion.occludes(ref.name);
                if (!isMcstructure && bulk::requestsJavaWater(ref)) resolved.javaExtraPaletteId = 1;
                if (!resolved.valid && firstBadId.empty()) firstBadId = model.empty() ? source : model;
                palette.push_back(std::move(source));
            }
            cell = resolved;
        }
        idFailures += !cell->valid;
        auto const extraId = isMcstructure ? nativeExtraId : cell->javaExtraPaletteId;
        pending.push_back({wx, wy, wz, cell->runtimeId, cell->paletteId, cell->occludes, extraId, !cell->valid});
        return true;
    };

    if (isMcstructure) {
        core::schematic::McstructureFile structure;
        auto const                       error = core::schematic::readMcstructure(path, structure);
        if (!error.ok()) {
            output.error("解析失败：{}（{}）", error.message, toUtf8String(path));
            return false;
        }
        // 结构文件内部坐标就是局部坐标，直接以 base 为原点。
        filePalette.resize(structure.palette.size());
        std::vector<std::uint32_t> nativeExtraIds(structure.palette.size());
        core::schematic::forEachBlock(structure, [&](core::schematic::BlockRef const& ref) {
            std::uint32_t extraId = 0;
            if (ref.extraPaletteIndex) {
                auto& id = nativeExtraIds[*ref.extraPaletteIndex];
                if (id == 0) {
                    auto const& extra = structure.palette[*ref.extraPaletteIndex];
                    id = static_cast<std::uint32_t>(extraPalette.size());
                    extraPalette.push_back(mapping::buildStateText(extra.name, extra.states));
                }
                extraId = id;
            }
            return pushBlock(baseX + ref.x, baseY + ref.y, baseZ + ref.z, ref,
                             structure.palette[ref.paletteIndex].name, extraId);
        });
    } else {
        core::schematic::LitematicFile litematic;
        auto const                       error = core::schematic::readLitematic(path, litematic);
        if (!error.ok()) {
            output.error("解析失败：{}（{}）", error.message, toUtf8String(path));
            return false;
        }

        auto const origin = litematic.regions.front().position;
        for (auto const& region : litematic.regions) {
            filePalette.assign(region.palette.size(), std::nullopt);
            core::schematic::forEachBlock(region, [&](core::schematic::BlockRef const& ref) {
                return pushBlock(
                    baseX + (ref.x - origin[0]),
                    baseY + (ref.y - origin[1]),
                    baseZ + (ref.z - origin[2]),
                    ref,
                    ref.name
                );
            });
            if (overflow) {
                break;
            }
        }
    }

    if (pending.empty()) {
        output.error("蓝图中没有非空气方块");
        return false;
    }

    auto const cull = cullInterior(pending, true);

    mBlocks.clear();
    mBlocks.reserve(pending.size());
    mPalette = std::move(palette);
    mExtraPalette = std::move(extraPalette);
    mIsBedrockSource = isMcstructure;
    std::int32_t minY = pending.front().y;
    std::int32_t maxY = pending.front().y;
    for (auto const& block : pending) {
        mBlocks.push_back(Entry{
            block.x,
            block.y,
            block.z,
            block.runtimeId,
            block.x - baseX,
            block.z - baseZ,
            block.paletteId,
            block.extraPaletteId,
            block.hidden,
        });
        minY = std::min(minY, block.y);
        maxY = std::max(maxY, block.y);
    }

    mIndex.clear();
    mIndex.reserve(mBlocks.size() * 2);
    for (std::uint32_t i = 0; i < mBlocks.size(); ++i) {
        mIndex.emplace(packKey(mBlocks[i].x, mBlocks[i].y, mBlocks[i].z), i);
    }

    // 子区块索引：放置后只需重编「那一个子区块」，不必扫全表。
    mSubchunkCells.clear();
    for (std::uint32_t i = 0; i < mBlocks.size(); ++i) {
        auto const& e = mBlocks[i];
        mSubchunkCells[packKey(e.x >> 4, e.y >> 4, e.z >> 4)].push_back(i);
    }
    mFilledCells.clear();
    mBrokenAt.clear();

    mFile   = toUtf8String(path.filename());

    // 轻松放置：把调色板一次性解析成「可放置的 Block」。
    // 一份投影的调色板通常只有几百项，运行时按格查询就退化成一次数组下标，
    // 不再有字符串解析、哈希和分配（见 easyplace/EasyPlace.cpp）。
    mPaletteBlocks.assign(mPalette.size(), nullptr);
    {
        auto&       placer = mapping::PlaceResolve::getInstance();
        std::size_t usable = 0;
        placer.ensureLoaded();
        for (std::size_t i = 0; i < mPalette.size(); ++i) {
            auto const resolved = placer.resolve(mPalette[i], mIsBedrockSource);
            mPaletteBlocks[i]  = resolved.block;
            if (resolved.block != nullptr) {
                ++usable;
            }
        }
        output.success("轻松放置调色板：{} 项（可放置 {} 项）", mPalette.size(), usable);
    }
    mBounds = LayerRange{minY, maxY};
    mShown  = LayerRange{minY, minY - 1}; // 空区间

    // 旋转基准：load 原点 + 原始 XZ 尺寸（顺时针 90° 后宽深互换）。
    mBaseX      = baseX;
    mBaseZ      = baseZ;
    mFootprintW = 0;
    mFootprintD = 0;
    for (auto const& entry : mBlocks) {
        mFootprintW = std::max(mFootprintW, entry.odx + 1);
        mFootprintD = std::max(mFootprintD, entry.odz + 1);
    }
    mRotation = 0;
    mMinX     = baseX;
    mMaxX     = baseX + mFootprintW - 1;
    mMinZ     = baseZ;
    mMaxZ     = baseZ + mFootprintD - 1;
    mShownIndices.clear();
    mActive = true;
    ++mStats.shows;

    output.success(
        "§b[会话就绪]§r {}：{} 格（仅隐藏内部 {} 格）→ 层 {} ~ {}（共 {} 层）",
        mFile,
        mBlocks.size(),
        cull.removed,
        minY,
        maxY,
        maxY - minY + 1
    );
    if (idFailures > 0) {
        output.error("{} 格没有可用虚影，仍保留放置目标；首例：{}", idFailures, firstBadId);
        std::uint32_t probeId{};
        if (!states.resolve("lit:g_generic", probeId)) {
            output.error("投影行为包未注册 lit:g_generic，请检查当前世界的 BP/RP");
        }
    }
    if (overflow) {
        output.error(
            "投影超过收集上限 {} 格，只处理了前 {} 格（改 config/projection.json 的 maxLoadBlocks 可放宽）",
            collectCap,
            collectCap
        );
    }
    return true;
}

} // namespace litematicabe::ghost
