#pragma once

#include <cstdint>

namespace litematicabe::ui {

// 木剑手势监听。
bool install();

void uninstall();

[[nodiscard]] bool installed();

// 实际启用的链路组合："animate" / "useitem" / "animate+useitem" / ""。
[[nodiscard]] char const* activePath();

// 分别记录收到的挥手包和实际打开面板的次数。
struct TriggerStats {
    std::uint64_t animateSwings{};
    std::uint64_t swordSwings{};
};

[[nodiscard]] TriggerStats triggerStats();

} // namespace litematicabe::ui
