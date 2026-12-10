#pragma once

#include <cstddef>
#include <string>

namespace litematicabe::ghost::share {

// 共享偏好按投影主人保存，控制台投影始终共享。
// 私有投影不绘制线框，因为线框无法按玩家隔离。

// 未记录的玩家默认共享。
[[nodiscard]] bool sharedFor(std::string const& playerName);

// 设置完成后立即写盘。
bool setShared(std::string const& playerName, bool shared);

bool toggle(std::string const& playerName);

// 只清除内存中的偏好，不写盘。
void clearAll();

[[nodiscard]] std::size_t privateCount();

bool load();

bool save();

[[nodiscard]] std::string describe();

[[nodiscard]] std::string describeFor(std::string const& playerName);

} // namespace litematicabe::ghost::share
