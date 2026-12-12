#include "LitematicaBE/ghost/ProjectionSession.h"

#include "LitematicaBE/core/schematic/LitematicFile.h"
#include "LitematicaBE/core/schematic/McstructureFile.h"
#include "LitematicaBE/core/schematic/OcclusionTable.h"
#include "LitematicaBE/core/util/TextEncoding.h"
#include "LitematicaBE/ghost/ProjectionLimits.h"
#include "LitematicaBE/ghost/SurfaceCull.h"
#include "LitematicaBE/mapping/BlockStateResolve.h"
#include "LitematicaBE/mapping/BlockStateText.h"
#include "LitematicaBE/mapping/GhostMap.h"
#include "LitematicaBE/mapping/PlaceRegistry.h"
#include "LitematicaBE/mapping/PlaceResolve.h"
#include "LitematicaBE/mapping/ProjectionMapping.h"
#include "LitematicaBE/mapping/RedstonePlacement.h"
#include "LitematicaBE/mapping/RedstoneWireGhost.h"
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
    auto& javaMap = mapping::JavaBlockMap::getInstance();
    if (!isMcstructure && !javaMap.loaded()) {
        output.error("Java 方块映射表未加载：{}", javaMap.lastError());
        return false;
    }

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
    std::vector<mapping::ProjectionModel> projectionPalette;
    std::vector<bool> inferWire;
    std::vector<mapping::PlaceResolve::Result> placementPalette;
    decltype(mAssistPlacementOverrides) assistPlacementOverrides;
    auto& placer = mapping::PlaceResolve::getInstance();
    std::size_t usable = 0;
    std::size_t incompleteJavaStates = 0;
    std::string firstUnsupported;
    std::vector<std::string> extraPalette(1); // 0 = 不写附加层
    std::unordered_map<std::string, std::uint32_t> javaExtraIds;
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
                resolved.paletteId = static_cast<std::uint32_t>(palette.size());
                auto rememberAssistTarget = [&](mapping::BedrockBlockState const& block) {
                    // 伸出的活塞头由活塞本体生成，蓝图中的头不单独消耗物品。
                    if (mapping::isPistonExtensionBlock(block.name)) {
                        assistPlacementOverrides.emplace(resolved.paletteId, nullptr);
                        return;
                    }
                    auto const inactive = mapping::inactiveRedstonePlacement(block);
                    if (!inactive) return;
                    auto const* target = isMcstructure
                        ? mapping::detail::lookupBedrockTarget(inactive->name, inactive->states)
                        : mapping::detail::lookupJavaTarget(inactive->name, inactive->states);
                    assistPlacementOverrides.emplace(resolved.paletteId, target);
                };
                if (isMcstructure) {
                    mapping::BedrockBlockState block{mapping::detail::withNamespace(sourceName), properties};
                    placementPalette.push_back(placer.resolve(block));
                    rememberAssistTarget(block);
                    if (block.name != sourceName) block.name = sourceName;
                    projectionPalette.push_back({std::move(block)});
                } else {
                    auto const mapped = javaMap.map(sourceName, properties);
                    placementPalette.push_back(placer.resolve(mapped, sourceName, !properties.empty()));
                    if (mapped.kind == mapping::JavaBlockMap::Kind::Mapped) rememberAssistTarget(mapped.primary);
                    projectionPalette.push_back(mapping::prepareProjectionModel(sourceName, properties, mapped.primary));
                    if (mapped.extra) {
                        auto extra = mapping::buildStateText(mapped.extra->name, mapped.extra->states);
                        auto [extraIt, extraInserted] = javaExtraIds.try_emplace(
                            extra, static_cast<std::uint32_t>(extraPalette.size())
                        );
                        if (extraInserted) extraPalette.push_back(std::move(extra));
                        resolved.javaExtraPaletteId = extraIt->second;
                    }
                    if (!mapped.unsupportedKeys.empty()) {
                        ++incompleteJavaStates;
                        if (firstUnsupported.empty()) {
                            firstUnsupported = source + " → " + mapped.unsupportedKeys.front();
                        }
                    }
                }
                inferWire.push_back(mapping::hasMissingWireConnections(projectionPalette.back().block));
                auto const assist = assistPlacementOverrides.find(resolved.paletteId);
                usable += (assist == assistPlacementOverrides.end() ? placementPalette.back().block : assist->second)
                    != nullptr;
                auto const model = mapping::projectionState(projectionPalette.back(), 0);
                resolved.valid = states.resolve(model, resolved.runtimeId);
                resolved.occludes = resolved.valid && occlusion.occludes(ref.name);
                if (!resolved.valid && firstBadId.empty()) firstBadId = model.empty() ? source : model;
                palette.push_back(std::move(source));
            }
            cell = resolved;
        }
        idFailures += !cell->valid;
        auto const extraId = isMcstructure ? nativeExtraId : cell->javaExtraPaletteId;
        pending.push_back({wx, wy, wz, cell->runtimeId, cell->paletteId, cell->occludes, extraId, !cell->valid,
                           cell->paletteId});
        return true;
    };

    if (isMcstructure) {
        core::schematic::McstructureFile structure;
        auto const                       error = core::schematic::readMcstructure(path, structure);
        if (!error.ok()) {
            output.error("解析失败：{}（{}）", error.message, toUtf8String(path));
            return false;
        }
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

    decltype(mIndex) index;
    index.reserve(pending.size() * 2);
    for (std::uint32_t i = 0; i < pending.size(); ++i) {
        auto const& block = pending[i];
        index.emplace(packKey(block.x, block.y, block.z), i);
    }

    // 同一原始红石状态可对应多种走线，按位置推断只用于虚影。
    if (std::ranges::any_of(inferWire, [](bool infer) { return infer; })) {
        std::unordered_map<std::string, PaletteCell> inferredModels;
        for (auto& block : pending) {
            if (!inferWire[block.paletteId]) continue;
            auto neighborAt = [&](int dx, int dy, int dz) -> mapping::RedstoneWireNeighbor {
                auto const neighbor = index.find(packKey(block.x + dx, block.y + dy, block.z + dz));
                if (neighbor == index.end()) return {};
                auto const& cell = pending[neighbor->second];
                auto const& model = projectionPalette[cell.paletteId].block;
                return {&model, cell.occludes};
            };
            auto model = projectionPalette[block.paletteId];
            if (!mapping::inferWireConnections(model.block.states, neighborAt)) continue;
            auto key = mapping::buildStateText(model.block.name, model.block.states);
            auto [pos, inserted] = inferredModels.try_emplace(std::move(key));
            auto& resolved = pos->second;
            if (inserted) {
                auto const ghost = mapping::projectionState(model, 0);
                resolved.valid = states.resolve(ghost, resolved.runtimeId);
                resolved.paletteId = static_cast<std::uint32_t>(projectionPalette.size());
                if (!resolved.valid && firstBadId.empty()) firstBadId = ghost;
                projectionPalette.push_back(std::move(model));
            }
            block.projectionPaletteId = resolved.paletteId;
            block.runtimeId = resolved.runtimeId;
            idFailures -= block.hidden;
            block.hidden = !resolved.valid;
            idFailures += block.hidden;
        }
    }
    auto const cull = cullInterior(pending, true);

    mBlocks.clear();
    mBlocks.reserve(pending.size());
    mPalette = std::move(palette);
    mExtraPalette = std::move(extraPalette);
    mProjectionPalette = std::move(projectionPalette);
    mPlacementPalette = std::move(placementPalette);
    mRotatedPlacementPalette.clear();
    mAssistPlacementOverrides = std::move(assistPlacementOverrides);
    mRotatedAssistPlacementOverrides.clear();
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
            block.projectionPaletteId,
        });
        minY = std::min(minY, block.y);
        maxY = std::max(maxY, block.y);
    }

    mIndex = std::move(index);

    mSubchunkCells.clear();
    for (std::uint32_t i = 0; i < mBlocks.size(); ++i) {
        auto const& e = mBlocks[i];
        mSubchunkCells[packKey(e.x >> 4, e.y >> 4, e.z >> 4)].push_back(i);
    }
    mFilledCells.clear();
    mBrokenAt.clear();

    mFile   = toUtf8String(path.filename());

    output.success("轻松放置调色板：{} 项（可放置 {} 项）", mPalette.size(), usable);
    if (incompleteJavaStates) {
        output.success("Java 调色板有 {} 项包含未转换属性，首例：{}", incompleteJavaStates, firstUnsupported);
    }
    mBounds = LayerRange{minY, maxY};
    mShown  = LayerRange{minY, minY - 1}; // 空区间
    mLastShown.reset();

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
            "投影超过收集上限 {} 格，只处理前 {} 格（详情见 config/projection.json maxLoadBlocks 项）",
            collectCap,
            collectCap
        );
    }
    return true;
}

} // namespace litematicabe::ghost
