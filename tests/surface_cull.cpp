#include "LitematicaBE/ghost/SurfaceCull.h"

#include <algorithm>
#include <cassert>

int main() {
    using namespace litematicabe::ghost;
    std::vector<PendingBlock> cells{{0, 0, 0, 7, 42, true}, {1, 0, 0, 8, 43, true},
        {-1, 0, 0, 8, 43, true}, {0, 1, 0, 8, 43, true}, {0, -1, 0, 8, 43, true},
        {0, 0, 1, 8, 43, true}, {0, 0, -1, 8, 43, true}};
    auto transparent = cells;
    transparent.back().occludes = false;
    assert(cullInterior(transparent).removed == 0);
    assert(transparent.front().paletteId == 42);
    auto placement = cells;
    assert(cullInterior(placement, true).removed == 1);
    assert(placement.size() == 7 && placement.front().hidden && placement.front().paletteId == 42);
    assert(!placement.back().hidden);
    assert(cullInterior(cells).removed == 1);
    assert(cells.size() == 6);
    assert(std::ranges::all_of(cells, [](auto const& cell) {
        return cell.paletteId == 43 && cell.runtimeId == 8;
    }));
}
