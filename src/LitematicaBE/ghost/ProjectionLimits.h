#pragma once

#include <cstddef>
#include <string>

namespace litematicabe::ghost::limits {

// 加载上限在表面剔除前生效。放置上限按单次命令计算。
struct Options {
    std::size_t maxLoadBlocks{400000};  // 一份投影最多收进会话的方块数（超出截断并在回显报错）
    std::size_t maxPlaceBlocks{200000}; // /lit place 单次写入世界的方块数（超出记 pending）
};

Options const& options();

bool loadOptions(std::string& error);
bool reloadOptions(std::string& error);

[[nodiscard]] std::string describe();

} // namespace litematicabe::ghost::limits
