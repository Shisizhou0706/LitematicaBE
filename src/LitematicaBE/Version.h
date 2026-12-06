#pragma once

#include <string_view>

namespace litematicabe {

// 版本唯一真源。xmake.lua 的 modVersion、lip.toml 的 version 和 CHANGELOG.md 的最新版本条目必须与这里一致。
// 可在仓库根目录运行 `python -m tools.lit_tools version` 校验。
inline constexpr std::string_view kVersion = "26.60.2";

// 目标平台基线，只用于日志与现场排查。
inline constexpr std::string_view kTargetBaseline = "BDS 1.26.60.x / LeviLamina 26.60.x";

} // namespace litematicabe
