#include "LitematicaBE/hologram/ShapeDrawer.h"

#include "LitematicaBE/hologram/BoxEdges.h"

#if defined(LITEMATICABE_WITH_HOLOGRAMLIB) && LITEMATICABE_WITH_HOLOGRAMLIB
#include <windows.h>
#include <hologramlib/HologramLib.h>
#endif

namespace litematicabe::hologram {

void ScopedBoxSet::show(std::string const& viewer, BoxVisual const& box) {
    auto const existing = mShown.find(viewer);
    if (existing != mShown.end()) {
        auto& entry = existing->second;
        if (entry.box == box) return;
        auto recolored = entry.box;
        recolored.color = box.color;
        if (recolored == box) {
            auto& drawer = ShapeDrawer::getInstance();
            bool ok = true;
            for (auto id : entry.ids) {
                if (id > 0 && !drawer.drawScoped(id, box, viewer)) ok = false;
            }
            if (ok) {
                entry.box = box;
                return;
            }
        }
        destroy(existing->second);
        mShown.erase(existing);
    }

    if (!ShapeDrawer::getInstance().available()) {
        return;
    }
    Entry entry{box};
    if (draw(entry, viewer)) {
        mShown.emplace(viewer, entry);
    } else {
        // 任意一条线失败时，收回已分配的所有句柄，不保留残缺的线框。
        destroy(entry);
    }
}

void ScopedBoxSet::hide(std::string const& viewer) {
    if (auto const it = mShown.find(viewer); it != mShown.end()) {
        destroy(it->second);
        mShown.erase(it);
    }
}

void ScopedBoxSet::retainOnly(std::unordered_set<std::string> const& viewers) {
    std::erase_if(mShown, [&](auto const& item) {
        if (viewers.contains(item.first)) {
            return false;
        }
        destroy(item.second);
        return true;
    });
}

void ScopedBoxSet::clear() {
    for (auto const& item : mShown) {
        destroy(item.second);
    }
    mShown.clear();
}

void ScopedBoxSet::destroy(Entry const& entry) {
    auto& drawer = ShapeDrawer::getInstance();
    for (auto const id : entry.ids) {
        drawer.destroy(id);
    }
}

bool ScopedBoxSet::draw(Entry& entry, std::string const& viewer) {
    auto& drawer = ShapeDrawer::getInstance();
    auto const& box = entry.box;
    auto const edges = boxEdges(box.min, box.max);
    static_assert(edges.size() == kEdgeCount);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        entry.ids[i] = drawer.createLine(edges[i][0], edges[i][1]);
        if (!drawer.drawScoped(entry.ids[i], box, viewer)) {
            return false;
        }
    }
    return true;
}

ShapeDrawer& ShapeDrawer::getInstance() {
    static ShapeDrawer instance;
    return instance;
}

void ShapeDrawer::resolve() {
#if defined(LITEMATICABE_WITH_HOLOGRAMLIB) && LITEMATICABE_WITH_HOLOGRAMLIB
    // 不自行加载或初始化前置。可选依赖晚加载时允许下次重试。
    HMODULE const module = ::GetModuleHandleW(L"HologramLib.dll");
    if (module == nullptr) {
        mReason = "HologramLib.dll not loaded";
        return;
    }
    mProbed = true;

    auto const stamp = reinterpret_cast<std::uint32_t (*)()>(::GetProcAddress(module, HOLOGLIB_ABI_STAMP_SYMBOL));
    if (stamp == nullptr || stamp() != HOLOGLIB_ABI_STAMP) {
        mReason = "HologramLib ABI stamp mismatch";
        return;
    }

    // x64 的 MSVC 名字修饰（clang-cl 同 ABI）；不依赖导入库有此函数。
    constexpr char kGetInstance[] = "?getInstance@IHologramLib@hologramlib@@SAAEAV12@XZ";
    auto const getInstance = reinterpret_cast<hologramlib::IHologramLib& (*)()>(
        ::GetProcAddress(module, kGetInstance)
    );
    if (getInstance == nullptr) {
        mReason = "getInstance export missing";
        return;
    }

    auto& lib = getInstance();
    // 本机 1.43.0 头文件的按玩家发送/设置维度/销毁接口；旧版本不降级为广播。
    constexpr std::uint32_t kScopedApiVersion = 0x012B00;
    if (lib.version() < kScopedApiVersion || lib.version() < HOLOGLIB_API_VERSION) {
        mReason = "HologramLib scoped shape API version mismatch";
        return;
    }
    mShapes = &lib.shapes();
    mReason = "ok";
#else
    mProbed = true;
    mReason = "compiled without HologramLib headers";
#endif
}

bool ShapeDrawer::available() {
    if (!mProbed) {
        resolve();
    }
    return mShapes != nullptr;
}

#if defined(LITEMATICABE_WITH_HOLOGRAMLIB) && LITEMATICABE_WITH_HOLOGRAMLIB

std::int64_t ShapeDrawer::createBox(Corner const& min, Corner const& max) {
    auto* const shapes = static_cast<hologramlib::IShapeDrawer*>(mShapes);
    return shapes->createBox(min[0], min[1], min[2], max[0], max[1], max[2]);
}

std::int64_t ShapeDrawer::createLine(Corner const& start, Corner const& end) {
    auto* const shapes = static_cast<hologramlib::IShapeDrawer*>(mShapes);
    return shapes->createLine(start[0], start[1], start[2], end[0], end[1], end[2]);
}

bool ShapeDrawer::drawScoped(std::int64_t id, BoxVisual const& box, std::string const& viewer) {
    auto* const shapes = static_cast<hologramlib::IShapeDrawer*>(mShapes);
    auto const& color = box.color;
    if (id <= 0 || !shapes->setDimension(id, box.dimension)
        || !shapes->setColor(id, color[0], color[1], color[2], color[3])) {
        return false;
    }
    // 参考实现显式关闭深度测试；本机 ABI 对非文本返回 false，不影响绘制。
    (void)shapes->setDepthTest(id, false);
    // 不用 draw/update：即使曾按玩家绘制，这两个方法仍会广播几何。
    return shapes->drawToPlayer(id, viewer);
}

void ShapeDrawer::destroy(std::int64_t id) {
    if (id > 0 && mShapes != nullptr) {
        auto* const shapes = static_cast<hologramlib::IShapeDrawer*>(mShapes);
        // 库会发送移除并释放句柄，只销毁本插件实际分配的 id。
        (void)shapes->destroy(id);
    }
}

#else

std::int64_t ShapeDrawer::createBox(Corner const&, Corner const&) { return 0; }
std::int64_t ShapeDrawer::createLine(Corner const&, Corner const&) { return 0; }
bool ShapeDrawer::drawScoped(std::int64_t, BoxVisual const&, std::string const&) { return false; }
void ShapeDrawer::destroy(std::int64_t) {}

#endif

} // namespace litematicabe::hologram
