#include "LitematicaBE/selection/SelectionStore.h"

#include "LitematicaBE/core/save/SaveConfig.h"
#include "LitematicaBE/hologram/ShapeDrawer.h"

#include "ll/api/service/Bedrock.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>

namespace litematicabe::selection {

namespace {

// 与旧项目 `SelectionTool` 同值：右键连点的双触发不会把第二点记成第一点。
constexpr std::int64_t kCooldownMs = 500;

Box boxOf(Point const& a, Point const& b) {
    Box box;
    box.minX  = std::min(a.x, b.x);
    box.minY  = std::min(a.y, b.y);
    box.minZ  = std::min(a.z, b.z);
    box.maxX  = std::max(a.x, b.x);
    box.maxY  = std::max(a.y, b.y);
    box.maxZ  = std::max(a.z, b.z);
    box.dimid = a.dimid;
    return box;
}

} // namespace

std::int64_t SelectionStore::nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()
    )
        .count();
}

SelectionStore& SelectionStore::getInstance() {
    static SelectionStore instance;
    return instance;
}

PickResult SelectionStore::record(std::string const& playerName, Point const& point) {
    PickResult result;
    auto&      entry = mEntries[playerName];
    auto const now   = nowMs();

    if (entry.lastPickMs != 0 && now - entry.lastPickMs < kCooldownMs) {
        result.status = PickStatus::Cooling;
        return result;
    }
    entry.lastPickMs = now;

    // 没有点，或者上一次已经选完 → 这次是新一轮的第一点。
    if (entry.points <= 0 || entry.points >= 2) {
        entry.pos1   = point;
        entry.points = 1;
        result.status = PickStatus::First;
        return result;
    }

    // 第二点必须与第一点同维度：跨维度的包围盒没有任何意义。
    if (entry.pos1.dimid != point.dimid) {
        result.status = PickStatus::DimensionMismatch;
        result.first  = entry.pos1;
        return result;
    }

    entry.pos2   = point;
    entry.points = 2;
    result.status   = PickStatus::Second;
    result.box      = boxOf(entry.pos1, entry.pos2);
    result.complete = true;
    return result;
}

bool SelectionStore::current(std::string const& playerName, Box& out) const {
    auto const it = mEntries.find(playerName);
    if (it == mEntries.end() || it->second.points < 2) {
        return false;
    }
    out = boxOf(it->second.pos1, it->second.pos2);
    return true;
}

int SelectionStore::pointCount(std::string const& playerName) const {
    auto const it = mEntries.find(playerName);
    return it == mEntries.end() ? 0 : it->second.points;
}

bool SelectionStore::firstPoint(std::string const& playerName, Point& out) const {
    auto const it = mEntries.find(playerName);
    if (it == mEntries.end() || it->second.points < 1) {
        return false;
    }
    out = it->second.pos1;
    return true;
}

std::int64_t SelectionStore::cooldownLeft(std::string const& playerName) const {
    auto const it = mEntries.find(playerName);
    if (it == mEntries.end() || it->second.lastPickMs == 0) {
        return 0;
    }
    auto const elapsed = nowMs() - it->second.lastPickMs;
    return elapsed < kCooldownMs ? kCooldownMs - elapsed : 0;
}

bool SelectionStore::clear(std::string const& playerName) {
    box::hide(playerName);
    return mEntries.erase(playerName) != 0;
}

void SelectionStore::clearAll() {
    box::hideAll();
    mEntries.clear();
}

std::size_t SelectionStore::prune(std::unordered_set<std::string> const& onlineNames) {
    std::size_t removed = 0;
    for (auto it = mEntries.begin(); it != mEntries.end();) {
        if (!onlineNames.contains(it->first)) {
            box::hide(it->first);
            it = mEntries.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}

namespace box {
namespace {

hologram::ScopedBoxSet gShown;

void showTo(::Player& player, Box const& box) {
    auto const& options = core::save::options();
    auto const name = player.getRealName();
    if (!options.showSelectionBox || static_cast<std::int32_t>(player.getDimensionId()) != box.dimid) {
        gShown.hide(name);
        return;
    }

    // 选区坐标为包含端，画完整格时各轴上界加一。
    constexpr std::int64_t kInclusiveToOuter = 1;
    auto const outer = [](std::int32_t value) {
        return static_cast<float>(static_cast<std::int64_t>(value) + kInclusiveToOuter);
    };
    // 连续色环：三通道相差三分之一圈，透明度以同一周期缓变。
    constexpr auto kCycle = std::chrono::milliseconds(9000);
    constexpr float kCircle = 2.0f * std::numbers::pi_v<float>;
    constexpr float kChannelOffset = kCircle / 3.0f;
    auto const time = std::chrono::steady_clock::now().time_since_epoch();
    auto const ms = std::chrono::duration_cast<std::chrono::milliseconds>(time) % kCycle;
    auto const angle = kCircle * static_cast<float>(ms.count()) / static_cast<float>(kCycle.count());
    auto const channel = [](float phase) { return 0.54f + 0.46f * std::cos(phase); };
    auto const alpha = 0.875f + 0.075f * std::sin(angle);
    gShown.show(name, hologram::BoxVisual{
        {static_cast<float>(box.minX), static_cast<float>(box.minY), static_cast<float>(box.minZ)},
        {outer(box.maxX), outer(box.maxY), outer(box.maxZ)},
        {channel(angle), channel(angle - kChannelOffset), channel(angle + kChannelOffset), alpha},
        box.dimid,
        options.boxStyle == core::save::BoxStyle::Box ? hologram::BoxStyle::Box : hologram::BoxStyle::Lines,
    });
}

} // namespace

void show(std::string const& playerName, Box const& box) {
    if (auto level = ::ll::service::getLevel()) {
        if (auto* player = level->getPlayer(playerName); player && player->getRealName() == playerName) {
            showTo(*player, box);
            return;
        }
    }
    hide(playerName);
}

void hide(std::string const& playerName) { gShown.hide(playerName); }

void hideAll() { gShown.clear(); }

void prune(std::unordered_set<std::string> const& onlineNames) {
    auto level = ::ll::service::getLevel();
    if (!level || !core::save::options().showSelectionBox) {
        hideAll();
        return;
    }
    gShown.retainOnly(onlineNames);
    auto const& store = SelectionStore::getInstance();
    level->forEachPlayer([&](::Player& player) {
        auto const name = player.getRealName();
        Box selected;
        if (onlineNames.contains(name) && store.current(name, selected)) {
            showTo(player, selected);
        } else {
            hide(name);
        }
        return true;
    });
}

std::size_t shownCount() { return gShown.size(); }

} // namespace box

} // namespace litematicabe::selection
