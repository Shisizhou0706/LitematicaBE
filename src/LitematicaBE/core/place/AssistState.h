#pragma once

#include <string_view>

namespace litematicabe::core::place {

// 只允许已知的几何状态。充能、含水、装填、占用、作物成熟等不是几何状态；未知键默认拒绝改写。
[[nodiscard]] constexpr bool isAssistGeometryKey(std::string_view key) {
    if (key.starts_with("minecraft:")) key.remove_prefix(std::string_view{"minecraft:"}.size());
    constexpr std::string_view geometry[] = {
        "cardinal_direction", "block_face", "facing_direction", "direction", "weirdo_direction",
        "torch_facing_direction", "pillar_axis", "vertical_half", "upside_down_bit", "corner",
        "connection_east", "connection_north", "connection_south", "connection_west",
        "wall_connection_type_east", "wall_connection_type_north", "wall_connection_type_south",
        "wall_connection_type_west", "wall_post_bit", "rail_direction", "ground_sign_direction",
    };
    for (auto const allowed : geometry) {
        if (key == allowed) return true;
    }
    return false;
}

// 部分技术/活跃方块用不同的方块名表示状态，不能只比较状态 NBT；不允许自定义方块。
[[nodiscard]] constexpr bool isAssistBlockName(std::string_view name) {
    constexpr std::string_view vanilla = "minecraft:";
    if (!name.starts_with(vanilla)) return false;
    name.remove_prefix(vanilla.size());
    if (name.empty() || name.starts_with("lit_") || name.starts_with("powered_")
        || name.starts_with("unpowered_") || name.ends_with("_arm_collision")
        || name.starts_with("double_") || name.ends_with("_double_slab")) return false;
    constexpr std::string_view blocked[] = {
        "air", "allow", "deny", "bedrock", "border_block", "barrier", "bubble_column", "end_gateway",
        "end_portal", "end_portal_frame", "fire", "frosted_ice", "light_block", "moving_block", "nether_portal",
        "piston_head", "portal", "respawn_anchor", "soul_fire", "structure_void", "unknown", "water", "flowing_water",
        "lava", "flowing_lava", "farmland", "composter", "cake", "cave_vines_body_with_berries",
        "cave_vines_head_with_berries", "item_frame", "glow_item_frame", "trip_wire", "redstone_wire",
    };
    for (auto const denied : blocked) {
        if (name == denied) return false;
    }
    return true;
}

// 两个注册表排列必须有相同的完整键集和标量类型；只允许几何值与基准排列不同。
// 注入目标要先和默认排列比较；同类型 EasyPlace 还要和引擎本次生成的排列比较。
template <class States, class IsScalar, class SameType>
[[nodiscard]] bool onlyAssistGeometryDiffers(States const& target, States const& baseline,
                                           IsScalar isScalar, SameType sameType) {
    if (target.size() != baseline.size()) return false;
    for (auto const& [key, value] : target) {
        if (!isScalar(value) || !baseline.contains(key)) return false;
        auto const& original = baseline.at(key);
        if (!sameType(value, original) || (!(value == original) && !isAssistGeometryKey(key))) return false;
    }
    return true;
}

} // namespace litematicabe::core::place

#if defined(LITEMATICABE_PISTON_AB) && LITEMATICABE_PISTON_AB
#include "LitematicaBE/core/place/PlaceGuard.h"
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/world/level/block/Block.h"

namespace litematicabe::core::place {

[[nodiscard]] inline bool onlyAssistGeometryDiffers(::Block const& target, ::Block const& baseline) {
    if (&target.getBlockType() != &baseline.getBlockType()) return false;
    auto const& desired = *target.mSerializationId;
    auto const& defaultState = *baseline.mSerializationId;
    if (!desired.contains("states", ::Tag::Type::Compound)
        || !defaultState.contains("states", ::Tag::Type::Compound)) return false;
    auto const scalar = [](auto const& value) {
        return value.template hold<::ByteTag>() || value.template hold<::IntTag>()
            || value.template hold<::StringTag>();
    };
    auto const sameType = [](auto const& a, auto const& b) { return a.get().getId() == b.get().getId(); };
    return onlyAssistGeometryDiffers(desired.at("states").get<::CompoundTag>(),
                                     defaultState.at("states").get<::CompoundTag>(), scalar, sameType);
}

[[nodiscard]] inline bool canInjectAssistState(::Block const& target) {
    auto const& type = target.getBlockType();
    ::Block const* const baseline = type.mDefaultState;
    return isAssistBlockName(type.getTypeName()) && !isRiskyType(type, RiskFilter{}) && baseline
        && onlyAssistGeometryDiffers(target, *baseline);
}

} // namespace litematicabe::core::place
#endif
