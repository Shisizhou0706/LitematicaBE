#pragma once

#include "LitematicaBE/selection/SelectionStore.h"

#include <cstddef>
#include <string>
#include <unordered_set>

class Player;
class ItemStack;
class BlockPos;

namespace litematicabe::selection {

// 木剑选点复用轻松放置的 Item::useOn 钩子，避免重复挂钩。
bool install();
void uninstall();
[[nodiscard]] bool installed();

// 返回 true 时拦截原版交互。
bool onUseOn(::Player& player, ::ItemStack& item, ::BlockPos const& pos, unsigned char face);

void clearSelection(std::string const& playerName);

[[nodiscard]] std::string describeSelection(std::string const& playerName);

} // namespace litematicabe::selection
