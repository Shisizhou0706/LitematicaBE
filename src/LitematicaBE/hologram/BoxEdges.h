#pragma once

#include <array>

namespace litematicabe::hologram {

using BoxCorner = std::array<float, 3>;
using BoxEdge = std::array<BoxCorner, 2>;

// 线段
constexpr std::array<BoxEdge, 12> boxEdges(BoxCorner const& min, BoxCorner const& max) {
    constexpr unsigned pairs[][2] = {
        {0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7}, {7, 6}, {6, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    auto const corner = [&](unsigned index) -> BoxCorner {
        return {(index & 1u) ? max[0] : min[0], (index & 2u) ? max[1] : min[1],
                (index & 4u) ? max[2] : min[2]};
    };
    std::array<BoxEdge, 12> edges{};
    for (unsigned i = 0; i < edges.size(); ++i) edges[i] = {corner(pairs[i][0]), corner(pairs[i][1])};
    return edges;
}

} // namespace litematicabe::hologram
