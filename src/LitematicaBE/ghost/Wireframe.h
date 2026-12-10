#pragma once

#include "LitematicaBE/hologram/ShapeDrawer.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>

class Player;

namespace litematicabe::ghost {

// 每个投影会话独立持有线框；选区使用相同的底层 ScopedBoxSet，不受此开关影响。
class Wireframe {
public:
    static Wireframe& getInstance();

    // viewers 是完整授权名单；只绘制给当前在 dimension 的玩家。
    // 两个角是实际世界坐标；包含端由调用方先加一。
    void show(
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
    );

    void hide(std::uint32_t id);
    void hideViewer(std::string const& viewer);
    void hideAll();

    void setEnabled(bool on);
    [[nodiscard]] bool enabled() const noexcept { return mEnabled; }
    [[nodiscard]] std::size_t count() const noexcept { return mEntries.size(); }

private:
    Wireframe() = default;

    std::unordered_map<std::uint32_t, hologram::ScopedBoxSet> mEntries;
    bool mEnabled{true};
};

} // namespace litematicabe::ghost
