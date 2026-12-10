#pragma once

#include <string>

class Player;

namespace litematicabe::core::place {

// 权限在执行时检查，仅限制玩家，不影响命令补全。
struct Options {
    bool requireAdmin{false};   // 需要 OP
    bool requireCreative{true}; // 需要创造模式
};

[[nodiscard]] Options const& options();

// 读 config/place.json（文件不存在就写一份默认的；缺字段用默认值并回写）。
// 返回值为false 时 error 是原因，调用方沿用旧值。
bool loadOptions(std::string& error);

// /lit reload 用：语义同 loadOptions，失败时保持原值。
bool reloadOptions(std::string& error);

// 该玩家现在能不能用 /lit place；不能时把中文原因写进 reason。
// 判定顺序：管理员 → 创造模式（先报身份，比「先切创造模式」更不容易误导）。
[[nodiscard]] bool checkAccess(::Player const& player, std::string& reason);

// /lit 摘要行。
[[nodiscard]] std::string describe();

} // namespace litematicabe::core::place
