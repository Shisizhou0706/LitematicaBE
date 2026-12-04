#pragma once

#include "LitematicaBE/mapping/BlockStateText.h"

namespace litematicabe::mapping {

// 投影和放置使用同一目标；旋转只影响投影模型。
std::string projectionState(std::string_view source, StatePairs const& properties, bool bedrock, unsigned turns);

} // namespace litematicabe::mapping
