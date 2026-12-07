#pragma once

#include <string>
#include <string_view>

class Block;
class BlockType;
class Inventory;
class ItemStackBase;

namespace litematicabe::core::place {

// BlockType 是注册表单例，风险判定按指针缓存。
struct RiskBits {
    bool multiblock{};  // 一次放置会写两格（门 / 床 / 双高植物），逐格改写会拼出残肢
    bool fluid{};       // 流体（水 / 流动水 / 岩浆）
};

struct RiskFilter {
    bool multiblock{true};
    bool fluid{true};
};

[[nodiscard]] RiskBits const& riskBitsOf(::BlockType const& type);

[[nodiscard]] bool isRiskyType(::BlockType const& type, RiskFilter filter);

[[nodiscard]] bool stackIsBlockType(::ItemStackBase const& stack, ::BlockType const& type);

// 优先检查 preferSlot。未找到时返回 -1。
[[nodiscard]] int findBlockItemSlot(::Inventory& inv, ::BlockType const& type, int preferSlot = -1);

// 统计包含潜影盒，skipSlot 可排除指定槽。
[[nodiscard]] int countBlockItem(::Inventory& inv, ::BlockType const& type, int skipSlot = -1);

// 先扣背包槽位，再扣潜影盒。返回实际扣除数量，由调用方同步背包。
[[nodiscard]] int takeBlockItem(::Inventory& inv, ::BlockType const& type, int want, int skipSlot = -1);

[[nodiscard]] bool isContainerStack(::ItemStackBase const& stack);

// 潜影盒内容会变化，每次读取当前 NBT。
[[nodiscard]] int countInContainer(::ItemStackBase const& stack, ::BlockType const& type);

[[nodiscard]] bool isFluidType(::BlockType const& type);

// 默认允许替换空气、流体及内置白名单，配置可以追加。
[[nodiscard]] bool isReplaceableForPrint(::Block const& block, std::string_view const* extra, unsigned extraCount);

} // namespace litematicabe::core::place
