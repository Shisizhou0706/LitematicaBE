#pragma once

#include "LitematicaBE/core/save/SaveConfig.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace litematicabe::ui {

// 页编号用于日志和诊断，新页追加到末尾。
enum class Page : int {
    Main         = 0,  // 主菜单
    Projects     = 1,  // 投影管理（会话列表 + 加载新投影）
    ProjectOps   = 2,  // 投影操作（对着某一会话）
    LoadNew      = 3,  // 新的投影（未加载的文件列表）
    Aux          = 4,  // 辅助功能（轻松放置 / 打印机 / 直接放置）
    Save         = 5,  // 选区保存（五种保存方式）
    SaveName     = 6,  // 保存设置（填名字，CustomForm）
    SaveAt       = 7,  // 坐标选区（两个填坐标入口 + 三种收尾）
    Display      = 8,  // 外观显示（分享 / 包围盒 / 旋转 / 分层）
    Layer        = 9,  // 分层显示
    LayerRange   = 10, // 显示特定层（CustomForm）
    About        = 11, // 关于投影
    Materials    = 12, // 材料统计
    Experimental = 13, // 实验性功能
};

[[nodiscard]] char const* pageName(Page page);

struct CellPos {
    int x{};
    int y{};
    int z{};
};

// 表单回调可能在玩家退出后执行，因此只保存玩家名。
struct PlayerUiState {
    Page page{Page::Main};

    std::int64_t lastSummonMs{};

    std::uint32_t targetSessionId{};

    core::save::Format pendingFormat{core::save::Format::Mcstructure};

    // 原点是合法坐标，是否填写须单独记录。
    CellPos selStart{};
    CellPos selEnd{};
    bool    selStartFilled{};
    bool    selEndFilled{};

    std::string lastResult;
    bool        lastResultError{};
    bool        airPlacementEnabled{};
    std::int64_t nextAirPlacementMs{};
};

// 只在服务端主线程访问。返回的引用在对应元素删除前有效。
class MenuState {
public:
    static MenuState& getInstance();

    PlayerUiState& get(std::string const& playerName);

    void erase(std::string const& playerName);

    std::size_t prune(std::unordered_set<std::string> const& onlineNames);

    [[nodiscard]] std::size_t size() const;

    static std::int64_t nowMs();

private:
    MenuState() = default;

    mutable std::mutex                             mMutex;
    std::unordered_map<std::string, PlayerUiState> mStates;
};

} // namespace litematicabe::ui
