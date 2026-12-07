#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace litematicabe::printer {

// 打印机在服务端线程定时执行，与直接放置共用单格写入和回读。
// 蓝图未声明的附加层保持原状。每轮最多同步一次背包。

struct Options {
    float range{5.0f};         // 手长：球心到方块中心的欧氏距离
    int   intervalMs{100};     // 每轮节拍（毫秒）
    int   maxPerRound{4};      // 每轮每玩家最多放几格
    int   eyeOffsetMilli{900}; // 球心相对脚部的 y 偏移（1000 = 1 格）

    bool creativeFree{true};      // 创造模式不扣料（背包没有也能放）
    bool consumeInSurvival{true}; // 生存模式扣 1 格/方块
    bool onlyAir{false};          // true = 只顶空气；false = 空气 + 可替换方块（草/雪层/流体…）
    bool layerLimited{true};      // 只打印 /lit layer 显示的层
    bool skipMultiblock{true};    // 跳过门/床/双高植物这类一次写两格的
    bool skipFluids{true};        // 跳过流体
    bool skipPlayerCells{true};   // 跳过玩家身体占用的格（免得把自己封住）

    bool respectPlayerBreaks{true};   // 玩家刚挖掉的格在冷却期内不补回（否则玩家拆不掉）
    int  playerBreakCooldownMs{3000}; // 破坏冷却（毫秒）

    int   notifyCooldownMs{1500}; // 缺料提示节流
    float maxRange{16.0f};        // 半径硬上限（防手滑写成 100）

    // 追加可覆盖的方块名，名称须包含命名空间。
    std::vector<std::string> extraReplaceable;
};

// 可重复安装。
bool               install();
void               uninstall();
[[nodiscard]] bool installed();

bool                      toggle(std::string const& playerName);
[[nodiscard]] bool        enabledFor(std::string const& playerName);
void                      clearAll();
[[nodiscard]] std::size_t enabledCount();

[[nodiscard]] Options const& options();

// 配置重载失败时保留当前配置。
bool reloadOptions();

struct Stats {
    std::uint64_t rounds{};             // 扫描轮数（有人开启时）
    std::uint64_t playerRuns{};         // 逐玩家执行次数
    std::uint64_t candidates{};         // 球内且属于投影、尚未填充的格
    std::uint64_t placed{};             // 真正写进世界的格数
    std::uint64_t alreadyRight{};       // 世界已是目标方块（顺手登记已填充）
    std::uint64_t occupiedSkipped{};    // 非空气且不允许顶掉
    std::uint64_t riskySkipped{};       // 多格 / 流体
    std::uint64_t playerCellSkipped{};  // 玩家身体占用的格
    std::uint64_t playerBreakSkipped{}; // 玩家刚挖掉、冷却期内不补的格
    std::uint64_t noItem{};             // 背包里没有目标方块
    std::uint64_t writeFailed{};        // setBlock 失败或回读不一致
    std::uint64_t inventorySyncs{};     // 背包同步次数（不是格数）
    std::uint64_t freePlaced{};         // 写成功但没扣到料（槽位在两步之间变了）
};

[[nodiscard]] Stats stats();

[[nodiscard]] std::string describe();

} // namespace litematicabe::printer
