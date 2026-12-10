#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace litematicabe::core::report {

// 材料按方块名和材质变体区分，忽略方向和开关状态。
struct MaterialCount {
    std::string   name;      // 方块名（去 minecraft: 前缀，保持文件口径：.litematic 是 Java 名）
    std::string   variant;   // 变体标签（中文如「红色」，空 = 无变体）
    std::string   state;     // 首次出现的完整状态串（诊断 / 排查映射用）
    std::uint64_t count{};   // 该材料在投影里占多少格
    bool          placeable{true}; // 全部状态都能解析成可放置方块（false = 有状态在当前映射下放不出来）
    std::uint32_t paletteId{}; // 样例状态对应的调色板下标
};

struct MaterialReport {
    std::vector<MaterialCount> items;             // 数量降序；同数量按名字、变体升序
    std::uint64_t              totalBlocks{};     // 参与统计的方块总数
    std::uint64_t              distinctStates{};  // 实际用到的调色板状态数（去重）
    std::uint64_t              unplaceable{};     // 映射失败（放不出来）的格数
};

// 越界调色板下标会跳过。palettePlaceable 非空时须与调色板一致。
MaterialReport countMaterials(
    std::vector<std::string> const&   paletteStates,
    std::vector<std::uint32_t> const& blockPaletteIds,
    std::vector<bool> const*          palettePlaceable = nullptr
);

struct ParsedState {
    std::string name;    // 去 minecraft: 前缀后的方块名
    std::string variant; // 变体中文标签（无则空）
    bool countsAsMaterial{true};
};

ParsedState parseStateText(std::string const& stateText);

// 中文标签只影响显示。未识别时返回空串。
[[nodiscard]] std::string materialVariantLabel(std::string const& key, std::string const& value);

} // namespace litematicabe::core::report
