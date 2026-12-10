#pragma once

#include "LitematicaBE/ui/MenuState.h"

#include <string>

class Player;

namespace litematicabe::ui {

// 客户端点击后会关闭表单，每页都要重新发送。
void summon(::Player& player);

// 打开 / 重绘指定页。
void showPage(::Player& player, Page page);

// 玩家下线时清掉面板状态（避免长期占内存）。
void forget(std::string const& playerName);

} // namespace litematicabe::ui
