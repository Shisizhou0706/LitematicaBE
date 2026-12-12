#pragma once

#include "LitematicaBE/core/report/MaterialCounter.h"
#include "LitematicaBE/ghost/BatchEncoder.h"
#include "LitematicaBE/mapping/PlaceResolve.h"
#include "LitematicaBE/mapping/ProjectionMapping.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class CommandOutput;
class Player;
class Block;
class BlockSource;

namespace litematicabe::printer {
struct SessionAccess;
}

namespace litematicabe::ghost {

// 虚影只存在于客户端。收回虚影时发送该位置的真实方块。
class ProjectionSession {
public:
    ProjectionSession(std::uint32_t id, std::string label, std::int32_t dimension);

    struct LayerRange {
        std::int32_t from{}; // 世界 y 下限（含）
        std::int32_t to{};   // 世界 y 上限（含）
    };

    [[nodiscard]] std::uint32_t id() const noexcept { return mId; }
    [[nodiscard]] std::int32_t dimension() const noexcept { return mDimension; }
    [[nodiscard]] std::string const& label() const noexcept { return mLabel; }

    // 只准备会话数据。失败原因写入 output。
    bool begin(::CommandOutput& output, std::filesystem::path const& file, int baseX, int baseY, int baseZ);

    // 显示指定层区间：先把当前显示的层收回，再发新区间。
    std::size_t showLayers(::CommandOutput& output, ::Player& player, std::int32_t from, std::int32_t to);

    std::size_t showLayer(::CommandOutput& output, ::Player& player, std::int32_t layer) {
        return showLayers(output, player, layer, layer);
    }

    // 无玩家时只准备待显示的方块批次。
    std::size_t prepareLayers(::CommandOutput& output, std::int32_t from, std::int32_t to);

    void reloadDisplay(::CommandOutput& output, ::Player& player);

    std::size_t clear(::CommandOutput& output, ::Player& player) { return clear(output, &player); }
    std::size_t clear(::CommandOutput& output, ::Player* player);

    // 绕加载原点顺时针转 90 度。player 为空时只更新缓存。
    std::size_t rotate(::CommandOutput& output, ::Player* player);

    struct PlaceOptions {
        bool        overwrite{};       // true：连目标位置已有的非空气方块也覆盖
        // 零表示使用配置中的 maxPlaceBlocks。
        std::size_t maxBlocks{};
        bool        clearGhost{true};  // 放置前先收回 ghost 显示层
        bool        dryRun{};          // true：只跑解析统计，不写世界（当前没有指令入口，留给调试/将来复用）
    };

    struct PlaceResult {
        std::size_t placed{};
        std::size_t skipped{};    // 目标位置非空气（overwrite=false）
        std::size_t unresolved{}; // 状态串解析不出可放置方块
        std::size_t failed{};     // setBlock 返回 false（区块未加载等）
        std::size_t pending{};    // 超出 maxBlocks 未处理
        std::size_t exact{};
        std::size_t mapped{};
        std::size_t defaulted{};
        std::size_t stateIgnored{};                 // 带状态但注册表没采纳（朝向/开关会丢）
        std::vector<std::string> ignoredSamples;    // 干跑时最多留 6 条
        std::size_t loadedChunks{};                 // 放置前拉起的区块数
        std::size_t failedChunks{};                 // 拉不起来的区块数
        std::size_t retried{};                      // 重载区块后重写成功的格数
        std::size_t mismatched{};                   // setBlock 报成功但回读不一致（假成功）
        std::string firstUnresolved;
        std::vector<std::string> unresolvedSamples; // 干跑时最多留 8 条，便于补映射表
        std::vector<std::string> defaultedSamples;  // 干跑：状态降级（只认出名字）的样例
    };

    // 按 Y、X、Z 的顺序放置，先放下层以支撑依附方块。
    PlaceResult place(
        ::CommandOutput&     output,
        ::Player*            player,
        std::int32_t         from,
        std::int32_t         to,
        PlaceOptions const&  options
    );

    // 重发前检查该玩家是否有权看到投影。
    void sendCachedTo(::Player& player);


    // 控制台创建的投影没有主人，始终共享。
    void setOwner(std::string owner);
    [[nodiscard]] std::string const& owner() const noexcept { return mOwner; }

    [[nodiscard]] bool privateMode() const;

    [[nodiscard]] bool visibleTo(std::string const& playerName) const;

    std::size_t revokeFrom(::Player& player);

    // 有显示层时框住该层范围，否则框住整份投影。
    void refreshWireframe();

    [[nodiscard]] std::int32_t rotation() const noexcept { return mRotation; }
    [[nodiscard]] bool         active() const noexcept { return mActive; }
    [[nodiscard]] std::string const& file() const noexcept { return mFile; }
    [[nodiscard]] std::string materialDescriptionId(core::report::MaterialCount const& item) const;
    [[nodiscard]] std::size_t  blockCount() const noexcept { return mBlocks.size(); }

    // 材料统计使用未剔除的全部方块，与当前显示层无关。
    [[nodiscard]] core::report::MaterialReport materials() const;
    [[nodiscard]] LayerRange   bounds() const noexcept { return mBounds; }
    [[nodiscard]] LayerRange   shown() const noexcept { return mShown; }

    [[nodiscard]] bool contains(std::int32_t x, std::int32_t y, std::int32_t z) const;

    // 返回 false 表示坐标不在投影内。命中时 out 为空表示无法解析目标方块。
    [[nodiscard]] bool
    targetCell(std::int32_t x, std::int32_t y, std::int32_t z, ::Block const*& out, bool shownOnly = false) const;

    // 记录放置进度，供打印机和放置后的显示补偿使用。
    void markFilled(std::int32_t x, std::int32_t y, std::int32_t z);
    [[nodiscard]] bool isFilled(std::int32_t x, std::int32_t y, std::int32_t z) const;
    [[nodiscard]] std::size_t filledCount() const noexcept { return mFilledCells.size(); }

    // 返回零表示坐标未命中或状态解析失败。
    [[nodiscard]] std::uint32_t ghostRuntimeIdAt(std::int32_t x, std::int32_t y, std::int32_t z) const;

    // 延迟期间玩家或打印机可能补回方块，重发虚影前必须确认该格仍是空气。
    void requestRepaint(std::int32_t x, std::int32_t y, std::int32_t z);

    [[nodiscard]] bool
    brokenRecently(std::int32_t x, std::int32_t y, std::int32_t z, std::int64_t cooldownMs) const;

    struct Stats {
        std::uint64_t shows{};
        std::uint64_t clears{};
        std::uint64_t clearedBlocks{};
        std::uint64_t sentPackets{};
        std::uint64_t repaints{};
        std::uint64_t resyncs{};
    };

    [[nodiscard]] Stats stats() const { return mStats; }

    struct MirrorInfo {
        std::size_t viewers{};
        std::size_t blocksPerViewer{};
        std::size_t displayBatches{};
    };

    [[nodiscard]] MirrorInfo mirror() const;

private:
    friend class ProjectionManager;
    friend struct printer::SessionAccess;

    struct Entry {
        std::int32_t  x{};    // 当前世界坐标（随旋转变化）
        std::int32_t  y{};
        std::int32_t  z{};
        std::uint32_t runtimeId{};
        std::int32_t  odx{};  // 相对 load 原点的原始 X（旋转前）
        std::int32_t  odz{};  // 相对 load 原点的原始 Z
        std::uint32_t paletteId{}; // 来源与真实放置调色板的下标
        std::uint32_t extraPaletteId{}; // mExtraPalette 下标，0 = 无附加层写入
        bool hidden{}; // 无模型或被表面剔除；放置始终保留
        std::uint32_t projectionPaletteId{};
    };

    [[nodiscard]] Entry const* findCell(std::int32_t x, std::int32_t y, std::int32_t z) const;
    [[nodiscard]] ::Block const* assistTargetBlock(Entry const& entry) const;

    static std::uint64_t packKey(std::int32_t x, std::int32_t y, std::int32_t z) noexcept;
    static void
    unpackKey(std::uint64_t key, std::int32_t& x, std::int32_t& y, std::int32_t& z) noexcept;

    std::size_t correctFilledFor(::Player& player);
    void correctAfterPlacement(::Player& player);
    std::size_t repaintSubchunkKeyFor(::Player& player, std::uint64_t subKey);
    [[nodiscard]] std::vector<HoloBlockChange>
    ghostChanges(::BlockSource& source, std::span<std::uint32_t const> indices) const;

    void repaintOne(std::int32_t x, std::int32_t y, std::int32_t z);
    void sendRepaint(std::int32_t x, std::int32_t y, std::int32_t z);
    void scheduleFilledCorrection(::Player& player);
    void invalidateDisplay();
    [[nodiscard]] bool acceptsViewer(::Player& player) const;
    [[nodiscard]] bool isShownY(std::int32_t y) const noexcept;
    [[nodiscard]] std::vector<EncodedPacket> encodeRestoration(::Player& player) const;
    std::size_t sendLayersTo(::Player& player);
    bool setDisplayLayers(::CommandOutput& output, ::Player* player, LayerRange range);

    std::uint32_t               mId{};
    std::int32_t                mDimension{};
    std::uint64_t               mDisplayGeneration{};
    bool                        mWireframeHidden{};
    std::string                 mLabel;
    std::string                 mOwner;
    bool                        mActive{};
    std::string                 mFile;
    std::vector<Entry>          mBlocks;
    std::unordered_map<std::uint64_t, std::uint32_t> mIndex;
    std::vector<std::uint32_t>   mShownIndices;
    // 每个批次属于同一子区块，保存其在 mShownIndices 中的结束下标。
    std::vector<std::size_t>     mShownBatchEnds;
    std::unordered_set<std::string> mViewers;

    // 保存已填充格在 mBlocks 中的下标。旋转或卸载时清空。
    std::unordered_set<std::uint32_t> mFilledCells;

    // 记录手动破坏时间，防止打印机立即补回。
    std::unordered_map<std::uint32_t, std::int64_t> mBrokenAt;

    std::unordered_set<std::uint64_t> mFilledSubchunks;

    // 按子区块索引方块，局部补发时无需扫描整个投影。
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> mSubchunkCells;

    // 原始状态串保留蓝图的 Java 或 Bedrock 格式。
    std::vector<std::string>                       mPalette;
    std::vector<std::string>                       mExtraPalette; // 附加层 Bedrock 状态，0 保留为空

    std::vector<mapping::ProjectionModel>      mProjectionPalette;
    std::vector<mapping::PlaceResolve::Result> mPlacementPalette;
    std::vector<mapping::PlaceResolve::Result> mRotatedPlacementPalette;
    // 存在空值时跳过辅助放置，缺项时使用普通放置调色板。
    std::unordered_map<std::uint32_t, ::Block const*> mAssistPlacementOverrides;
    std::unordered_map<std::uint32_t, ::Block const*> mRotatedAssistPlacementOverrides;

    auto const& placementPalette() const {
        return mRotation == 0 ? mPlacementPalette : mRotatedPlacementPalette;
    }

    std::int32_t                mBaseX{};
    std::int32_t                mBaseZ{};
    std::int32_t                mFootprintW{};
    std::int32_t                mFootprintD{};
    std::int32_t                mRotation{};
    // 当前旋转下的世界 XZ 包围盒（含端点），线框按 [min, max + 1] 使用。
    std::int32_t                mMinX{};
    std::int32_t                mMaxX{};
    std::int32_t                mMinZ{};
    std::int32_t                mMaxZ{};
    LayerRange                  mBounds{};
    LayerRange                  mShown{};
    std::optional<LayerRange>   mLastShown;
    Stats                       mStats{};
};

} // namespace litematicabe::ghost
