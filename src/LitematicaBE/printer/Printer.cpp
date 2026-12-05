#include "LitematicaBE/printer/Printer.h"

#include "LitematicaBE/core/place/AssistState.h"
#include "LitematicaBE/core/place/PlaceGuard.h"
#include "LitematicaBE/ghost/CellWrite.h"
#include "LitematicaBE/ghost/ProjectionManager.h"
#include "LitematicaBE/ghost/ProjectionSession.h"
#include "LitematicaBE/mapping/PlaceResolve.h"
#include "LitematicaBE/printer/PrinterConfig.h"

#include "ll/api/mod/Mod.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/thread/ServerThreadExecutor.h"

#include "mc/world/actor/Actor.h"
#include "mc/world/actor/player/Inventory.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ChunkPos.h"
#include "mc/world/level/GameType.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockType.h"
#include "mc/world/level/chunk/ChunkSource.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace litematicabe::printer {

struct SessionAccess {
    static bool target(ghost::ProjectionSession const& session, int x, int y, int z,
                       ::Block const*& primary, ::Block const*& extra, bool& hasExtra) {
        auto const* entry = session.findCell(x, y, z);
        auto const& palette = session.placementPalette();
        if (!entry || entry->paletteId >= palette.size()) return false;
        primary = palette[entry->paletteId].block;
        if (!primary) return false;
        hasExtra = entry->extraPaletteId != 0;
        if (!hasExtra) return true;
#if defined(LITEMATICABE_PISTON_AB) && LITEMATICABE_PISTON_AB
        (void)extra;
        return true; // 不解析附加层；调用方在候选阶段跳过整格。
#else
        if (entry->extraPaletteId >= session.mExtraPalette.size()) return false;
        extra = mapping::PlaceResolve::getInstance().resolve(session.mExtraPalette[entry->extraPaletteId], true).block;
        return extra != nullptr;
#endif
    }
};

namespace {

namespace place = litematicabe::core::place;

// 全部状态都在服务端主线程读写（定时器 / 命令回调同一线程），因此不加锁。
Options                                       gOptions{};
bool                                          gInstalled{false};
bool                                          gRunning{false};
std::unordered_set<std::string>               gEnabled;
Stats                                         sStats{};
std::unordered_map<std::string, std::int64_t> gLastNoticeMs;

std::int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// 同一玩家同一类提示的最小间隔。
bool noticeAllowed(::Player& player, std::int64_t cooldownMs) {
    auto const now  = nowMs();
    auto&      last = gLastNoticeMs[player.getRealName()];
    if (last != 0 && now - last < cooldownMs) {
        return false;
    }
    last = now;
    return true;
}

void notifyMissingItem(::Player& player, ::BlockType const& type) {
    if (!noticeAllowed(player, gOptions.notifyCooldownMs)) {
        return;
    }
    player.sendMessage("§e[投影打印机] 背包里没有 §f" + type.getTypeName() + "§e，已跳过该格§r");
}

void notifyNoShownLayer(::Player& player) {
    if (!noticeAllowed(player, gOptions.notifyCooldownMs)) {
        return;
    }
    player.sendMessage("§e[投影打印机] 先 /lit layer <from> [to] 选定要打印的层§r");
}

// 玩家碰撞盒（0.6 × 1.8，脚在 pos.y）是否与该格相交。
bool overlapsPlayer(::Player& player, int x, int y, int z) {
    auto const  pos  = player.getPosition();
    float const minX = pos.x - 0.3f;
    float const maxX = pos.x + 0.3f;
    float const minZ = pos.z - 0.3f;
    float const maxZ = pos.z + 0.3f;
    float const minY = pos.y;
    float const maxY = pos.y + 1.8f;

    return maxX > static_cast<float>(x) && minX < static_cast<float>(x + 1) && maxZ > static_cast<float>(z)
        && minZ < static_cast<float>(z + 1) && maxY > static_cast<float>(y) && minY < static_cast<float>(y + 1);
}

struct Candidate {
    int            x{};
    int            y{};
    int            z{};
    float          dist2{};
    ::Block const* target{}; //< 该格投影要求的目标方块（注册表单例，整轮有效）
    ::Block const* extra{};  //< nullptr = 蓝图未声明附加层
};

bool prepareCell(::BlockSource& source, ::BlockPos const& pos) {
    if (pos.y < source.getMinHeight() || pos.y >= source.getMaxHeight()) return false;
    if (!source.getChunkAt(pos)) {
        (void)source.getChunkSource().$getOrLoadChunk(::ChunkPos{pos}, ::ChunkSource::LoadMode::None, false);
    }
    return source.getChunkAt(pos) != nullptr;
}

bool canReplace(::Block const& current, bool onlyAir, std::vector<std::string_view> const& extraReplaceable) {
    return current.isAir() || (!onlyAir && place::isReplaceableForPrint(
        current, extraReplaceable.data(), static_cast<unsigned>(extraReplaceable.size())));
}

void runForPlayer(::Player& player, ghost::ProjectionSession& session);

void runOnce() {
    auto level = ::ll::service::getLevel();
    if (!level) {
        return;
    }
    auto* session = ghost::ProjectionManager::getInstance().active();
    if (session == nullptr || !session->active()) {
        return;
    }

    level->forEachPlayer([session](::Player& player) {
        if (!enabledFor(player.getRealName())) {
            return true;
        }
        if (player.isDead()) {
            return true;
        }
        if (player.getPlayerGameType() == ::GameType::Spectator
            || static_cast<std::int32_t>(player.getDimensionId()) != session->dimension()
            || !session->visibleTo(player.getRealName())) {
            return true;
        }
        runForPlayer(player, *session);
        return true;
    });

    ++sStats.rounds;
}

void runForPlayer(::Player& player, ghost::ProjectionSession& session) {
    ++sStats.playerRuns;

    // ── 范围：先按层限制收窄 y，再与投影自身范围求交 ──
    auto span = session.bounds();
    if (gOptions.layerLimited) {
        auto const shown = session.shown();
        if (shown.from > shown.to) {
            notifyNoShownLayer(player);
            return;
        }
        span.from = std::max(span.from, shown.from);
        span.to   = std::min(span.to, shown.to);
    }

    auto const  ground = player.getPosition();
    float const cx     = ground.x;
    float const cy     = ground.y + static_cast<float>(gOptions.eyeOffsetMilli) / 1000.0f;
    float const cz     = ground.z;
    float const range  = gOptions.range;
    float const range2 = range * range;

    int const yLow  = std::max(span.from, static_cast<int>(std::floor(cy - range)));
    int const yHigh = std::min(span.to, static_cast<int>(std::floor(cy + range)));
    if (yLow > yHigh) {
        return;
    }

    int const radiusCells = static_cast<int>(std::ceil(range));
    int const xLow        = static_cast<int>(std::floor(cx)) - radiusCells;
    int const xHigh       = static_cast<int>(std::floor(cx)) + radiusCells;
    int const zLow        = static_cast<int>(std::floor(cz)) - radiusCells;
    int const zHigh       = static_cast<int>(std::floor(cz)) + radiusCells;

    // ── 候选：球内 + 属于投影 + 还没填充（targetCell 内部先做 XZ AABB 拒绝） ──
    std::vector<Candidate> candidates;
    candidates.reserve(128);
    for (int y = yLow; y <= yHigh; ++y) {
        for (int x = xLow; x <= xHigh; ++x) {
            for (int z = zLow; z <= zHigh; ++z) {
                float const dx = static_cast<float>(x) + 0.5f - cx;
                float const dy = static_cast<float>(y) + 0.5f - cy;
                float const dz = static_cast<float>(z) + 0.5f - cz;
                float const d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > range2) {
                    continue;
                }
                ::Block const* target = nullptr;
                ::Block const* extra = nullptr;
                bool hasExtra = false;
                if (!SessionAccess::target(session, x, y, z, target, extra, hasExtra)) {
                    continue; // 不在投影里，或声明的层无法解析
                }
#if defined(LITEMATICABE_PISTON_AB) && LITEMATICABE_PISTON_AB
                if (hasExtra || !place::canInjectAssistState(*target)) {
                    ++sStats.riskySkipped;
                    continue;
                }
#endif
                if (!hasExtra && session.isFilled(x, y, z)) {
                    continue;
                }
                // 玩家刚拆掉这一格：冷却期内不补，否则玩家永远拆不掉打印区，
                // 而且「挖掉 → 补回」会反复触发 ghost 补发，容易踩到叠加态。
                if (gOptions.respectPlayerBreaks && session.brokenRecently(x, y, z, gOptions.playerBreakCooldownMs)) {
                    ++sStats.playerBreakSkipped;
                    continue;
                }
                if (gOptions.skipPlayerCells && overlapsPlayer(player, x, y, z)) {
                    ++sStats.playerCellSkipped;
                    continue;
                }
                candidates.push_back({x, y, z, d2, target, extra});
            }
        }
    }
    sStats.candidates += candidates.size();
    if (candidates.empty()) {
        return;
    }

    // 自下而上（依附 / 下落类先落地），同层由近到远。
    std::sort(candidates.begin(), candidates.end(), [](Candidate const& a, Candidate const& b) {
        if (a.y != b.y) {
            return a.y < b.y;
        }
        return a.dist2 < b.dist2;
    });

    // ── 逐格放置 ──
    auto&      source     = player.getDimensionBlockSource();
    auto&      inv        = player.getInventory();
    auto const opts       = gOptions; // 本轮快照：reload 不会在一轮中途改参数
    bool const creative   = player.getPlayerGameType() == ::GameType::Creative;
#if defined(LITEMATICABE_PISTON_AB) && LITEMATICABE_PISTON_AB
    bool const needItem   = !creative || !opts.creativeFree;
#else
    bool const needItem   = creative ? !opts.creativeFree : opts.consumeInSurvival;
#endif
    int const  preferSlot = player.getSelectedItemSlot();

    std::vector<std::string_view> extraReplaceable;
    extraReplaceable.reserve(opts.extraReplaceable.size());
    for (auto const& name : opts.extraReplaceable) {
        extraReplaceable.emplace_back(name);
    }

    place::RiskFilter riskFilter;
    riskFilter.blockEntity = opts.skipBlockEntities;
    riskFilter.multiblock  = opts.skipMultiblock;
    riskFilter.fluid       = opts.skipFluids;

    int  placed   = 0;
    bool invDirty = false;

    for (auto const& cell : candidates) {
        if (placed >= opts.maxPerRound) {
            break;
        }

        ::BlockPos const pos{cell.x, cell.y, cell.z};
        if (!prepareCell(source, pos)) {
            ++sStats.writeFailed;
            continue;
        }
        auto const& current = source.getBlock(pos);
        auto const* currentExtra = cell.extra ? &source.getExtraBlock(pos) : nullptr;
        bool const primaryChange = current != *cell.target;
        bool const extraChange = currentExtra && *currentExtra != *cell.extra;

        // 轻松放置只核对主层；打印时必须回读蓝图声明的两层。
        if (!primaryChange && !extraChange) {
            if (!session.isFilled(cell.x, cell.y, cell.z)) {
                session.markFilled(cell.x, cell.y, cell.z);
                ++sStats.alreadyRight;
            }
            continue;
        }
        if ((primaryChange && !canReplace(current, opts.onlyAir, extraReplaceable))
            || (extraChange && !canReplace(*currentExtra, opts.onlyAir, extraReplaceable))) {
            ++sStats.occupiedSkipped;
            continue;
        }

        auto const& targetType = cell.target->getBlockType();
        if (place::isRiskyType(targetType, riskFilter)
            || (extraChange && place::isRiskyType(cell.extra->getBlockType(), riskFilter))) {
            ++sStats.riskySkipped;
            continue;
        }

        // 只补附加层不重复扣主方块材料。创造模式默认豁免。
        bool const needsPrimaryItem = needItem && primaryChange;
        int slot = -1;
        if (needsPrimaryItem) {
            slot = place::findBlockItemSlot(inv, targetType, preferSlot);
            if (slot < 0) {
                ++sStats.noItem;
                notifyMissingItem(player, targetType);
                continue;
            }
        }

#if defined(LITEMATICABE_PISTON_AB) && LITEMATICABE_PISTON_AB
        // 先预扣，避免同步的方块更新回调换槽后，方块已经落地但无料可扣。
        ::ItemStack refund;
        if (needsPrimaryItem) {
            refund = inv.getItem(slot);
            refund.mCount = 1;
            inv.removeItem(slot, 1);
            invDirty = true;
        }
        auto const written = ghost::detail::writeCell(source, pos, *cell.target, nullptr);
        if (!written.primaryOk && !refund.isNull() && source.getBlock(pos) == current) {
            auto const& remaining = inv.getItem(slot);
            if (remaining.isNull()) {
                inv.setItem(slot, refund);
            } else if (remaining.sameItemAndAuxAndBlockData(refund)
                       && !remaining.mUserData.get() && !refund.mUserData.get()
                       && remaining.mCount < remaining.getMaxStackSize()) {
                ::ItemStack restored{remaining};
                ++restored.mCount;
                inv.setItem(slot, restored);
            } else {
                (void)inv.addItem(refund);
            }
        }
#else
        auto const written = ghost::detail::writeCell(source, pos, *cell.target, cell.extra);

        // 主层已落地就扣主材料，即使附加层失败；之后重试只补附加层，不重复扣料。
        if (written.primaryOk && needsPrimaryItem) {
            if (!place::stackIsBlockType(inv.getItem(slot), targetType)) {
                slot = place::findBlockItemSlot(inv, targetType, preferSlot);
            }
            if (slot >= 0) {
                inv.removeItem(slot, 1);
                invDirty = true;
            } else {
                ++sStats.freePlaced;
            }
        }
#endif

        if (!written.primaryOk || !written.extraOk) {
            if (written.primaryOk && primaryChange) ++placed; // 部分写入也计入本轮限额
            ++sStats.writeFailed;
            continue;
        }

        // ghost 层：蓝图要求的层都已落地，后续发包跳过这格。
        session.markFilled(cell.x, cell.y, cell.z);
        ++placed;
        ++sStats.placed;
    }

    if (invDirty) {
        // 一轮一次批量同步，而不是每格一包。
        player.sendInventory(false);
        ++sStats.inventorySyncs;
    }
}

void scheduleTick(std::int64_t delayMs) {
    ::ll::thread::ServerThreadExecutor::getDefault().executeAfter(
        []() {
            if (!gRunning) {
                return;
            }
            if (!gEnabled.empty()) {
                runOnce();
            }
            scheduleTick(gOptions.intervalMs);
        },
        std::chrono::milliseconds(delayMs)
    );
}

} // namespace

bool install() {
    if (gInstalled) {
        return true;
    }
    if (!reloadOptions()) {
        // 配置读失败不算致命：用默认值继续跑，玩家仍然可以 /lit printer 打开。
        gOptions = Options{};
    }
    gInstalled = true;
    gRunning   = true;
    scheduleTick(gOptions.intervalMs);

    if (auto mod = ::ll::mod::NativeMod::current()) {
        mod->getLogger().info(
            "printer armed (per-player /lit printer): range={} intervalMs={} maxPerRound={} onlyAir={} "
            "layerLimited={} creativeFree={} consumeInSurvival={}",
            gOptions.range,
            gOptions.intervalMs,
            gOptions.maxPerRound,
            gOptions.onlyAir,
            gOptions.layerLimited,
            gOptions.creativeFree,
            gOptions.consumeInSurvival
        );
    }
    return true;
}

void uninstall() {
    gRunning   = false;
    gInstalled = false;
    gEnabled.clear();
    gLastNoticeMs.clear();
}

bool installed() { return gInstalled; }

bool toggle(std::string const& playerName) {
    if (auto const it = gEnabled.find(playerName); it != gEnabled.end()) {
        gEnabled.erase(it);
        return false;
    }
    gEnabled.insert(playerName);
    return true;
}

bool enabledFor(std::string const& playerName) { return gEnabled.find(playerName) != gEnabled.end(); }

void clearAll() { gEnabled.clear(); }

std::size_t enabledCount() { return gEnabled.size(); }

Options const& options() { return gOptions; }

bool reloadOptions() {
    Options     next{};
    std::string error;
    if (!loadOptionsFile(next, error)) {
        if (auto mod = ::ll::mod::NativeMod::current()) {
            mod->getLogger().warn("printer config NOT reloaded: {}", error);
        }
        return false;
    }
    gOptions = std::move(next);
    return true;
}

Stats stats() { return sStats; }

std::string describe() {
    char buf[384]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "投影打印机：%s / %zu 人在用 / 已放 %llu / 已就位 %llu / 缺料 %llu / 占用跳过 %llu / 风险跳过 %llu"
        " / 破坏冷却 %llu / 失败 %llu / 半径 %.1f 格",
        gInstalled ? "开" : "关",
        gEnabled.size(),
        static_cast<unsigned long long>(sStats.placed),
        static_cast<unsigned long long>(sStats.alreadyRight),
        static_cast<unsigned long long>(sStats.noItem),
        static_cast<unsigned long long>(sStats.occupiedSkipped),
        static_cast<unsigned long long>(sStats.riskySkipped),
        static_cast<unsigned long long>(sStats.playerBreakSkipped),
        static_cast<unsigned long long>(sStats.writeFailed),
        static_cast<double>(gOptions.range)
    );
    return buf;
}

} // namespace litematicabe::printer
