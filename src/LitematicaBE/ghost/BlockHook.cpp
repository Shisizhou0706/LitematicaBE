#include "LitematicaBE/ghost/BlockHook.h"

#include "LitematicaBE/ghost/ProjectionManager.h"

#include "ll/api/memory/Hook.h"

#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/DimensionType.h"

#include <atomic>
#include <cstdint>

namespace litematicabe::ghost {

namespace {

std::atomic<std::uint64_t> gSetCalls{0};
SetBlockFilter             gFilter = nullptr;
BlockReplacementObserver   gReplacementObserver = nullptr;

::BlockSource* gCapturedSource = nullptr;
bool           gCaptureInstalled{false};

// BlockSource::$getBlock 有两个重载，先转成确定类型再交给 hook 宏。
using GetBlockPosFn = ::Block const& (::BlockSource::*)(::BlockPos const&) const;

GetBlockPosFn const kGetBlockPos = static_cast<GetBlockPosFn>(&::BlockSource::$getBlock);

LL_TYPE_INSTANCE_HOOK(
    BlockSourceCaptureHook,
    ll::memory::HookPriority::Highest,
    ::BlockSource,
    kGetBlockPos,
    ::Block const&,
    ::BlockPos const& pos
) {
    if (gCapturedSource == nullptr) {
        gCapturedSource = thisFor<::BlockSource>();
    }
    return origin(pos);
}

ll::memory::HookRegistrar<BlockSourceCaptureHook> gCaptureHook;

// 玩家挖掘和放置都经过 setBlock。只有写入空气时才补发虚影。
LL_TYPE_INSTANCE_HOOK(
    BlockSetHook,
    ll::memory::HookPriority::Normal,
    ::BlockSource,
    &::BlockSource::$setBlock,
    bool,
    ::BlockPos const&              pos,
    ::Block const&                 block,
    int                            updateFlags,
    ::ActorBlockSyncMessage const* syncMsg,
    ::BlockChangeContext const&    changeSourceContext
) {
    ++gSetCalls;
    if (gCapturedSource == nullptr) {
        gCapturedSource = thisFor<::BlockSource>();
    }

    // 在原调用前替换方块，避免客户端收到两次更新。
    if (auto const filter = gFilter; filter != nullptr && !block.isAir()) {
        ::Block const* replacement = nullptr;
        switch (filter(*thisFor<::BlockSource>(), pos, block, replacement)) {
        case SetBlockVerdict::Deny:
            return false;
        case SetBlockVerdict::Replace:
            if (replacement != nullptr) {
                bool const result = origin(pos, *replacement, updateFlags, syncMsg, changeSourceContext);
                if (result && gReplacementObserver) gReplacementObserver(pos, block, *replacement);
                return result;
            }
            break;
        case SetBlockVerdict::Pass:
        default:
            break;
        }
    }

    bool const result = origin(pos, block, updateFlags, syncMsg, changeSourceContext);
    if (result && block.isAir()) {
        ProjectionManager::getInstance().requestRepaintAt(pos.x, pos.y, pos.z,
                                                          static_cast<std::int32_t>(this->getDimensionId()));
    }
    return result;
}

ll::memory::HookRegistrar<BlockSetHook> gSetHook;
bool                                    gInstalled{false};

} // namespace

void installBlockChangedHook() {
    if (gInstalled) {
        return;
    }
    gSetHook.hook();
    gInstalled = true;
}

void uninstallBlockChangedHook() {
    if (!gInstalled) {
        return;
    }
    gSetHook.unhook();
    gInstalled = false;
}

bool blockHookInstalled() { return gInstalled; }

std::uint64_t blockSetCalls() { return gSetCalls.load(); }

void setBlockFilter(SetBlockFilter fn, BlockReplacementObserver observer) {
    gFilter = fn;
    gReplacementObserver = observer;
}

SetBlockFilter blockFilter() { return gFilter; }

bool installBlockSourceCapture() {
    if (gCapturedSource != nullptr || gCaptureInstalled) {
        return true;
    }
    try {
        gCaptureHook.hook();
        gCaptureInstalled = true;
    } catch (...) {
        gCaptureInstalled = false;
    }
    return gCaptureInstalled;
}

bool blockSourceCaptureInstalled() { return gCaptureInstalled; }

::BlockSource* capturedBlockSource() { return gCapturedSource; }

void stopBlockSourceCapture() {
    if (gCaptureInstalled) {
        try {
            gCaptureHook.unhook();
        } catch (...) {
        }
        gCaptureInstalled = false;
    }
}

} // namespace litematicabe::ghost
