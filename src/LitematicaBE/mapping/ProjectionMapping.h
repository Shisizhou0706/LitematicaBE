#pragma once

#include "LitematicaBE/mapping/JavaBlockMap.h"

namespace litematicabe::mapping {

struct ProjectionModel {
    BedrockBlockState block;
    std::string sourceAlias;
    StatePairs javaPistonStates;
};

ProjectionModel prepareProjectionModel(
    std::string_view source, StatePairs const& properties, BedrockBlockState const& target
);
std::string projectionState(ProjectionModel const& model, unsigned turns);

} // namespace litematicabe::mapping
