#include "LitematicaBE/ghost/ProjectionManager.h"

#include "LitematicaBE/core/util/TextEncoding.h"

#include "ll/api/mod/Mod.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/Bedrock.h"

#include "mc/server/commands/CommandOutput.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace litematicabe::ghost {

ProjectionManager& ProjectionManager::getInstance() {
    static ProjectionManager instance;
    return instance;
}

std::string ProjectionManager::nextLabel(std::string const& file) const {
    return file;
}

ProjectionSession* ProjectionManager::create(
    ::CommandOutput&             output,
    std::filesystem::path const& file,
    int                          baseX,
    int                          baseY,
    int                          baseZ,
    std::string const&           owner,
    std::int32_t                 dimension
) {
    auto const id = mNextId++;
    auto session  = std::make_unique<ProjectionSession>(id, nextLabel(util::toUtf8(file.filename())), dimension);
    session->setOwner(owner);

    if (!session->begin(output, file, baseX, baseY, baseZ)) {
        return nullptr;
    }

    auto* raw      = session.get();
    mSessions[id]  = std::move(session);
    mActiveId      = id;
    return raw;
}

ProjectionSession* ProjectionManager::active() {
    auto const it = mSessions.find(mActiveId);
    return it == mSessions.end() ? nullptr : it->second.get();
}

ProjectionSession* ProjectionManager::find(std::uint32_t id) {
    auto const it = mSessions.find(id);
    return it == mSessions.end() ? nullptr : it->second.get();
}

void ProjectionManager::forEachSession(std::function<bool(ProjectionSession&)> const& fn) {
    if (!fn) {
        return;
    }
    // mSessions 是 std::map，天然按 id 升序。回调里允许 select/remove 之外的读操作；
    // 删除会话请走 remove()，不要在回调里直接改容器。
    for (auto& [id, session] : mSessions) {
        (void)id;
        if (session && !fn(*session)) {
            return;
        }
    }
}

bool ProjectionManager::select(::CommandOutput& output, std::uint32_t id) {
    if (mSessions.find(id) == mSessions.end()) {
        output.error("没有 #{} 这份投影（用 /lit projects 查看）", id);
        return false;
    }
    mActiveId = id;
    auto& session = *mSessions[id];
    output.success(
        "已选中 #{} {}（{} 格，层 {}~{}）",
        session.id(),
        session.label(),
        session.blockCount(),
        session.bounds().from,
        session.bounds().to
    );
    return true;
}

bool ProjectionManager::remove(::CommandOutput& output, std::uint32_t id, ::Player* player) {
    auto const it = mSessions.find(id);
    if (it == mSessions.end()) {
        output.error("没有 #{} 这份投影（用 /lit projects 查看）", id);
        return false;
    }

    auto& session = *it->second;
    session.clear(output, player);

    output.success("已删除投影 #{} {}（{} 格）", session.id(), session.label(), session.blockCount());
    mSessions.erase(it);

    if (mActiveId == id) {
        mActiveId = mSessions.empty() ? 0 : mSessions.rbegin()->first;
        if (auto* next = active()) {
            output.success("当前选中切换到 #{} {}", next->id(), next->label());
        }
    }
    return true;
}

void ProjectionManager::applyShareChange(::Player& player, bool shared) {
    auto level = ::ll::service::getLevel();
    if (!level) {
        return;
    }

    auto const owner = player.getRealName();
    for (auto& [id, session] : mSessions) {
        (void)id;
        if (session->owner() != owner) {
            continue; // 只动自己放置的投影，别人的可见性跟他自己的开关走
        }

        if (shared) {
            // 私有 → 共享：把当前显示层补发给所有在线玩家（sendCachedTo 自带可见性判定）。
            level->forEachPlayer([&](::Player& p) {
                session->sendCachedTo(p);
                return true;
            });
        } else {
            // 共享 → 私有：把旁人屏幕上已经出现的 ghost 擦掉。
            // 先丢队列：不然排队中的 ghost 包会在收回之后才到，投影又「冒」出来。
            level->forEachPlayer([&](::Player& p) {
                if (p.getRealName() == owner) {
                    return true;
                }
                session->revokeFrom(p);
                return true;
            });
        }

        // 线框与投影使用相同的玩家可见性。
        session->refreshWireframe();
    }

    if (auto mod = ::ll::mod::NativeMod::current()) {
        mod->getLogger().info(
            "share switch applied: owner='{}' shared={} sessions={}",
            owner,
            shared,
            mSessions.size()
        );
    }
}

void ProjectionManager::list(::CommandOutput& output) const {
    if (mSessions.empty()) {
        output.success("当前没有投影会话（/lit load <file> [x y z] 新建）");
        return;
    }

    output.success("§b[投影列表]§r 共 {} 份，#{} 为当前选中", mSessions.size(), mActiveId);
    for (auto const& [id, session] : mSessions) {
        auto const  mirror = session->mirror();
        auto const& stats  = session->stats();
        auto const  shown  = session->shown();
        char        shownText[64]{};
        if (mirror.displayBatches == 0) {
            std::snprintf(shownText, sizeof(shownText), "未显示");
        } else {
            std::snprintf(shownText, sizeof(shownText), "层 %d~%d（%zu 批）", shown.from, shown.to, mirror.displayBatches);
        }

        output.success(
            "{}#{} {}｜{} 格｜层 {}~{}｜旋转 {}°｜{}｜{}｜重发 {} 次",
            id == mActiveId ? "§a→ §r" : "  ",
            id,
            session->label(),
            session->blockCount(),
            session->bounds().from,
            session->bounds().to,
            session->rotation(),
            shownText,
            session->privateMode() ? "私有（仅主人可见）" : "共享",
            stats.resyncs
        );
    }
    output.success("§7/lit select <id> 切换；/lit remove <id> 收回并删除；/lit share [true|false] 改可见性§r");
}

void ProjectionManager::requestRepaintAt(std::int32_t x, std::int32_t y, std::int32_t z, std::int32_t dimension) {
    if (!mPolling) {
        return;
    }
    for (auto& [id, session] : mSessions) {
        (void)id;
        if (!session->active() || session->dimension() != dimension) {
            continue;
        }
        if (session->contains(x, y, z)) {
            session->requestRepaint(x, y, z);
            ++mRepaints;
        }
    }
}

bool ProjectionManager::targetBlockAt(
    std::int32_t x, std::int32_t y, std::int32_t z, ::Player const& player, ::Block const*& out, bool shownOnly
) const {
    out               = nullptr;
    bool inProjection = false;
    auto const dimension = static_cast<std::int32_t>(player.getDimensionId());
    auto const name = player.getRealName();
    for (auto const& [id, session] : mSessions) {
        (void)id;
        if (!session->active() || session->dimension() != dimension || !session->visibleTo(name)) {
            continue;
        }
        ::Block const* cell = nullptr;
        if (!session->targetCell(x, y, z, cell, shownOnly)) {
            continue;
        }
        inProjection = true;
        if (cell != nullptr) {
            out = cell;
            return true;
        }
    }
    return inProjection;
}

void ProjectionManager::onCellFilled(std::int32_t x, std::int32_t y, std::int32_t z, ::Player& player) {
    if (!mPolling) {
        return;
    }
    auto const dimension = static_cast<std::int32_t>(player.getDimensionId());
    for (auto& [id, session] : mSessions) {
        (void)id;
        if (!session->active() || session->dimension() != dimension || !session->contains(x, y, z)) {
            continue;
        }
        session->markFilled(x, y, z);
        session->scheduleFilledCorrection(player);
    }
}

std::size_t ProjectionManager::filledCellCount() const {
    std::size_t total = 0;
    for (auto const& [id, session] : mSessions) {
        (void)id;
        total += session->filledCount();
    }
    return total;
}

void ProjectionManager::sendCachedTo(::Player& player) {
    for (auto& [id, session] : mSessions) {
        (void)id;
        session->sendCachedTo(player);
        ++mResyncs;
    }
}

void ProjectionManager::refreshWireframes() {
    for (auto& [id, session] : mSessions) {
        (void)id;
        session->refreshWireframe();
    }
}

ProjectionManager::Stats ProjectionManager::stats() const {
    Stats stats;
    stats.sessions = mSessions.size();
    stats.active   = mActiveId;
    stats.repaints = mRepaints;
    stats.resyncs  = mResyncs;
    return stats;
}

} // namespace litematicabe::ghost
