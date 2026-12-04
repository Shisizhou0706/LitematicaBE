#include "LitematicaBE/ghost/Wireframe.h"

#include "mc/world/actor/player/Player.h"

#include <windows.h>

#include <unordered_set>

namespace litematicabe::ghost {

namespace {

bool wireframeDisabledByEnv() {
    static bool const disabled = [] {
        wchar_t value[8]{};
        return ::GetEnvironmentVariableW(L"LITEMATICABE_NO_WIREFRAME", value, 8) > 0;
    }();
    return disabled;
}

} // namespace

Wireframe& Wireframe::getInstance() {
    static Wireframe instance;
    return instance;
}

void Wireframe::show(
    std::uint32_t id,
    std::int32_t dimension,
    std::span<::Player* const> viewers,
    float x1,
    float y1,
    float z1,
    float x2,
    float y2,
    float z2,
    float r,
    float g,
    float b,
    float a
) {
    if (!mEnabled || wireframeDisabledByEnv() || viewers.empty()) {
        hide(id);
        return;
    }

    std::unordered_set<std::string> eligible;
    for (auto const* player : viewers) {
        if (player != nullptr && static_cast<std::int32_t>(player->getDimensionId()) == dimension) {
            eligible.insert(player->getRealName());
        }
    }

    auto& shown = mEntries[id];
    shown.retainOnly(eligible);
    hologram::BoxVisual const box{{x1, y1, z1}, {x2, y2, z2}, {r, g, b, a}, dimension};
    for (auto const& name : eligible) {
        shown.show(name, box);
    }
    if (shown.size() == 0) {
        mEntries.erase(id);
    }
}

void Wireframe::hide(std::uint32_t id) {
    if (auto const it = mEntries.find(id); it != mEntries.end()) {
        it->second.clear();
        mEntries.erase(it);
    }
}

void Wireframe::hideViewer(std::string const& viewer) {
    for (auto it = mEntries.begin(); it != mEntries.end();) {
        it->second.hide(viewer);
        if (it->second.size() == 0) {
            it = mEntries.erase(it);
        } else {
            ++it;
        }
    }
}

void Wireframe::hideAll() {
    for (auto& item : mEntries) {
        item.second.clear();
    }
    mEntries.clear();
}

void Wireframe::setEnabled(bool on) {
    mEnabled = on;
    if (!on) {
        hideAll();
    }
}

} // namespace litematicabe::ghost
