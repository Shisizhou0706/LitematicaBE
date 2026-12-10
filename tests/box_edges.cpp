#include "LitematicaBE/hologram/BoxEdges.h"

#include <cassert>
#include <set>

int main() {
    using namespace litematicabe::hologram;
    for (auto const& bounds : {BoxEdge{{{-120, 63, -10}, {-119, 64, -9}}},
                               BoxEdge{{{1240, -52, -810}, {1271, -40, -805}}}}) {
        auto const edges = boxEdges(bounds[0], bounds[1]);
        std::set<BoxCorner> corners;
        std::set<BoxEdge> unique;
        for (auto edge : edges) {
            int changedAxes = 0;
            for (unsigned axis = 0; axis < 3; ++axis) {
                for (auto const& point : edge) {
                    assert(point[axis] == bounds[0][axis] || point[axis] == bounds[1][axis]);
                }
                changedAxes += edge[0][axis] != edge[1][axis];
            }
            assert(changedAxes == 1);
            corners.insert(edge[0]);
            corners.insert(edge[1]);
            if (edge[1] < edge[0]) std::swap(edge[0], edge[1]);
            assert(unique.insert(edge).second);
        }
        assert(corners.size() == 8 && unique.size() == 12);
    }
}
