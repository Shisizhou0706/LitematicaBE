#pragma once

#include "LitematicaBE/mapping/BlockStateText.h"
#include "LitematicaBE/mapping/PlaceResolve.h"

namespace litematicabe::mapping::detail {

// 严格验证目标状态；不能用注册表隐式补出的默认态代替请求态。
::Block const* lookupJavaTarget(
    std::string const& name, StatePairs const& states, bool requireStateless = false
);

// 原生结构调色板已经携带完整的排列，不能静默补出缺失状态。
::Block const* lookupBedrockTarget(std::string const& name, StatePairs const& states);

// 消费者共用已命中的注册表状态，而不是重新翻译源数据。
std::string javaTargetText(::Block const& block, std::string const& name, StatePairs const& requested);

std::string withNamespace(std::string_view name);

} // namespace litematicabe::mapping::detail
