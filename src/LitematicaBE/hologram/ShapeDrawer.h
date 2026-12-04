#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace litematicabe::hologram {

enum class BoxStyle { Box, Lines };

struct BoxVisual {
    // 世界空间的两个角；方块范围的调用方负责先把包含端转换为 max + 1。
    std::array<float, 3> min;
    std::array<float, 3> max;
    std::array<float, 4> color;
    std::int32_t dimension;
    BoxStyle style{BoxStyle::Box};

    bool operator==(BoxVisual const&) const = default;
};

// 调用仅限服务器线程。每个实例对应一个逻辑框；每位观看者独占一组句柄。
// 所有者在逻辑框关闭、观看者失去权限或插件停用时调用相应的 hide / clear。
class ScopedBoxSet {
public:
    ScopedBoxSet() = default;
    ScopedBoxSet(ScopedBoxSet const&) = delete;
    ScopedBoxSet& operator=(ScopedBoxSet const&) = delete;

    void show(std::string const& viewer, BoxVisual const& box);
    void hide(std::string const& viewer);
    void retainOnly(std::unordered_set<std::string> const& viewers);
    void clear();
    [[nodiscard]] std::size_t size() const noexcept { return mShown.size(); }

private:
    static constexpr std::size_t kEdgeCount = 12;

    struct Entry {
        BoxVisual box;
        std::array<std::int64_t, kEdgeCount> ids{};
    };

    static void destroy(Entry const& entry);
    static bool draw(Entry& entry, std::string const& viewer);

    std::unordered_map<std::string, Entry> mShown;
};

// 前置由加载器管理；能力探测失败时仅停用辅助框，不影响方块投影。
class ShapeDrawer {
public:
    static ShapeDrawer& getInstance();
    [[nodiscard]] bool available();
    [[nodiscard]] char const* reason() const noexcept { return mReason; }

private:
    friend class ScopedBoxSet;

    ShapeDrawer() = default;
    void resolve();

    using Corner = std::array<float, 3>;
    [[nodiscard]] std::int64_t createBox(Corner const& min, Corner const& max);
    [[nodiscard]] std::int64_t createLine(Corner const& start, Corner const& end);
    [[nodiscard]] bool drawScoped(std::int64_t id, BoxVisual const& box, std::string const& viewer);
    void destroy(std::int64_t id);

    void* mShapes{};
    bool mProbed{};
    char const* mReason{"not probed"};
};

} // namespace litematicabe::hologram
