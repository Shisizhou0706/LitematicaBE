#include "LitematicaBE/mapping/PistonGhost.h"
#include <cassert>
#include <string>

int main() {
    using namespace litematicabe::mapping;
    assert(pistonGhost("minecraft:piston", {{"facing", "north"}, {"extended", "true"}}, false, 0) == "lit:g_piston_side_extended_f3");
    assert(pistonGhost("minecraft:piston", {{"facing", "north"}}, false, 1) == "lit:g_piston_side_f4");
    assert(pistonGhost("minecraft:piston_head", {{"facing", "up"}, {"type", "sticky"}}, false, 3) == "lit:g_sticky_piston_head_f1");
    assert(pistonGhost("minecraft:sticky_piston_arm_collision", {{"minecraft:facing_direction", "5"}}, true, 1) == "lit:g_sticky_piston_head_f3");
    assert(pistonGhost("minecraft:piston", {{"facing_direction", "9"}}, true, 0).empty());
    constexpr std::array<unsigned, 6> models{0, 1, 3, 2, 5, 4};
    for (unsigned direction = 0; direction < models.size(); ++direction) {
        GhostProperties const mapped{{"facing_direction", std::to_string(direction)}};
        assert(structGenPistonGhost("piston", mapped, {{"extended", "true"}}, 0)
               == "lit:g_piston_side_extended_f" + std::to_string(models[direction]));
        assert(structGenPistonGhost("sticky_piston_arm_collision", mapped, {}, 4)
               == "lit:g_sticky_piston_head_f" + std::to_string(models[direction]));
    }
    assert(structGenPistonGhost("piston", {{"facing_direction", "2"}}, {}, 1) == "lit:g_piston_side_f4");
    assert(structGenPistonGhost("piston", {{"facing_direction", "9"}}, {}, 0).empty());
    for (auto face : kPistonGhostFaces) {
        assert(rotatePistonFace(face, 4) == face);
        assert(rotatePistonFace(rotatePistonFace(face, 1), 3) == face);
    }
}
