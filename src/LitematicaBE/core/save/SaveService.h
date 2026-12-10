#pragma once

#include "LitematicaBE/core/save/SaveConfig.h"
#include "LitematicaBE/selection/SelectionStore.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

class BlockSource;
class CommandOutput;
class Player;

namespace litematicabe::core::save {

struct SaveRequest {
    std::string name;   // 玩家给的名字（可带扩展名，会被剥掉）
    std::string author; // 玩家名 / console
    Format      format{Format::Mcstructure};
    bool        verify{false}; // 写完回读逐格比对
};

struct SaveResult {
    bool                              ok{};
    std::vector<std::filesystem::path> files;
    std::uint64_t                     volume{};
    std::size_t                       nonAir{};
    std::size_t                       palette{};
    std::size_t                       bytes{};
    std::size_t                       loadedChunks{};
    std::size_t                       failedChunks{};
    std::uint64_t                     liquidCells{};
    std::uint64_t                     entities{};
    std::size_t                       verifyChecked{};
    std::size_t                       verifyMatched{};
    std::size_t                       verifyFailed{};
    std::string                       error;
};

// 按选区维度查找 BlockSource。找不到时返回 nullptr。
::BlockSource* acquireSource(::Player* player, std::int32_t dimid, std::string& how);

// 名字清理：去扩展名、去路径分隔符与 <>:"|?*，空名兜底 selection。
std::string sanitizeName(std::string const& raw);

// 目标文件路径：<模组目录>/schematics/<name>.<ext>。
std::filesystem::path targetPath(std::string const& name, Format format);

// 保存选区：检查门槛/体积/同名 → 扫描一遍 → 按格式落盘 → 可选回读自检。
// 所有面向玩家的回显都写进 output；返回值与 result 同步。
bool saveSelection(
    ::CommandOutput&            output,
    ::Player*                   player,
    selection::Box const&       box,
    SaveRequest const&          request,
    SaveResult&                 result
);

// /lit savediag <x> <y> <z>：打印 mSerializationId 的原始名字、状态值和类型。
void diagnoseBlock(::CommandOutput& output, ::Player* player, int x, int y, int z);

// 设置 LITEMATICABE_SELF_TEST 后，启动时延迟执行一次导出和回读。
// 参数依次是两点坐标、可选文件名和格式。
bool runSelfTestFromEnv();

} // namespace litematicabe::core::save
