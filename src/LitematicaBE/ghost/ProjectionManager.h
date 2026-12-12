#pragma once

#include "LitematicaBE/ghost/ProjectionSession.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>

class CommandOutput;
class Player;
class Block;

namespace litematicabe::ghost {

class ProjectionManager {
public:
    static ProjectionManager& getInstance();

    // owner 为空表示控制台创建，投影始终共享。
    ProjectionSession* create(
        ::CommandOutput&              output,
        std::filesystem::path const&  file,
        int                           baseX,
        int                           baseY,
        int                           baseZ,
        std::string const&            owner = {},
        std::int32_t                  dimension = 0
    );

    void applyShareChange(::Player& player, bool shared);

    [[nodiscard]] ProjectionSession* active();
    [[nodiscard]] ProjectionSession* find(std::uint32_t id);

    // 按 ID 升序遍历。回调返回 false 时停止。
    void forEachSession(std::function<bool(ProjectionSession&)> const& fn);

    bool select(::CommandOutput& output, std::uint32_t id);
    bool remove(::CommandOutput& output, std::uint32_t id, ::Player* player);
    void list(::CommandOutput& output) const;

    void requestRepaintAt(std::int32_t x, std::int32_t y, std::int32_t z, std::int32_t dimension);

    // 返回 false 表示坐标不在该玩家可用的投影内。命中时 out 仍可能为空，表示解析失败。
    [[nodiscard]] bool targetBlockAt(
        std::int32_t x, std::int32_t y, std::int32_t z, ::Player const& player, ::Block const*& out,
        bool shownOnly = false
    ) const;

    // 放下真方块后标记已填充，下一刻同步真方块并补发相邻虚影。
    void onCellFilled(std::int32_t x, std::int32_t y, std::int32_t z, ::Player& player);

    [[nodiscard]] std::size_t filledCellCount() const;

    void sendCachedTo(::Player& player);

    void refreshWireframes();

    void start();
    void stop();

    struct Stats {
        std::size_t   sessions{};
        std::uint32_t active{};
        std::uint64_t repaints{};
        std::uint64_t resyncs{};
    };

    [[nodiscard]] Stats stats() const;

private:
    ProjectionManager() = default;

    void schedulePoll(std::int64_t delayMs);

    void schedulePump(std::int64_t delayMs);
    void pollPlayers();
    void forgetViewer(std::string const& name);
    [[nodiscard]] std::string nextLabel(std::string const& file) const;

    std::map<std::uint32_t, std::unique_ptr<ProjectionSession>> mSessions;
    std::uint32_t mNextId{1};
    std::uint32_t mActiveId{0};

    bool          mPolling{};
    std::uint32_t mPollTicks{};
    std::uint64_t mRunGeneration{};

    std::unordered_map<std::string, std::int32_t> mSeenDimension;
    std::unordered_map<std::string, bool>         mSeenAlive;

    struct PosKey {
        std::int32_t x{};
        std::int32_t y{};
        std::int32_t z{};
    };

    std::unordered_map<std::string, PosKey> mSeenPos;
    std::unordered_set<std::string>         mPendingResend;

    std::uint64_t mRepaints{};
    std::uint64_t mResyncs{};
};

} // namespace litematicabe::ghost
