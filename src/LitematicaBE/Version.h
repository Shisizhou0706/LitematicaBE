#pragma once

#include <string_view>

namespace litematicabe {

// 版本须与 xmake.lua、lip.toml 和变更记录一致。
inline constexpr std::string_view kVersion = "26.60.3";

// 目标平台基线，只用于日志与现场排查。
inline constexpr std::string_view kTargetBaseline = "BDS 1.26.60.x / LeviLamina 26.60.x";

} // namespace litematicabe
