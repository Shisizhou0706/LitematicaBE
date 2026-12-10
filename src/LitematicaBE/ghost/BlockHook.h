#pragma once

#include <cstdint>

class Block;
class BlockPos;
class BlockSource;

namespace litematicabe::ghost {

enum class SetBlockVerdict : std::uint8_t {
    Pass,    // 不干预，按原方块写入
    Replace, // 改写为 out 指向的方块（引擎只发一次更新，不闪帧）
    Deny,    // 拒绝本次写入（返回 false，引擎不会扣物品）
};

// 返回 Replace 时必须填写 out。回调内调用 setBlock 会重入。
using SetBlockFilter = SetBlockVerdict (*)(
    ::BlockSource&,
    ::BlockPos const&,
    ::Block const&,
    ::Block const*&
);

// 只在替换方块成功写入后回调，参数分别为原请求和替换方块。
using BlockReplacementObserver = void (*)(::BlockPos const&, ::Block const&, ::Block const&);

// 传入 nullptr 清除过滤器。
void setBlockFilter(SetBlockFilter fn, BlockReplacementObserver observer = nullptr);
[[nodiscard]] SetBlockFilter blockFilter();

// 服务端缺少方块变化事件，改由 BlockSource 钩子接收。
void installBlockChangedHook();
void uninstallBlockChangedHook();

[[nodiscard]] bool          blockHookInstalled();
std::uint64_t               blockSetCalls();

// 返回值只表示钩子已安装。世界空闲时可能尚未捕获到实例。
bool installBlockSourceCapture();

bool blockSourceCaptureInstalled();

::BlockSource* capturedBlockSource();

void stopBlockSourceCapture();

} // namespace litematicabe::ghost
