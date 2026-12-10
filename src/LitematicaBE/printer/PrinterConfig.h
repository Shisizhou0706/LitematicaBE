#pragma once

#include "LitematicaBE/printer/Printer.h"

#include <string>

namespace litematicabe::printer {

// 配置缺失时写入默认值。解析失败时返回 false，调用方继续使用旧值。
bool loadOptionsFile(Options& out, std::string& error);

} // namespace litematicabe::printer
