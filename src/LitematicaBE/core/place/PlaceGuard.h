#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Block;
class BlockType;
class Inventory;
class ItemStack;
class ItemStackBase;
class Player;

namespace litematicabe::core::place {

struct PairPart {
    bool secondary{};
    int dx{}, dy{}, dz{}; // 从下半格或床尾指向另一半

    bool operator==(PairPart const&) const = default;
};

[[nodiscard]] std::optional<PairPart> pairPart(::Block const& block);

[[nodiscard]] bool stackIsBlockType(::ItemStackBase const& stack, ::BlockType const& type);

// 优先检查 preferSlot。未找到时返回 -1。
[[nodiscard]] int findBlockItemSlot(::Inventory& inv, ::BlockType const& type, int preferSlot = -1);

[[nodiscard]] bool hasBlockItem(::Inventory& inv, ::BlockType const& type, int skipSlot = -1);

// 统计包含潜影盒，skipSlot 可排除指定槽。
[[nodiscard]] int countBlockItem(::Inventory& inv, ::BlockType const& type, int skipSlot = -1);

// 先扣背包槽位，再扣潜影盒。返回实际扣除数量，由调用方同步背包。
[[nodiscard]] int takeBlockItem(::Inventory& inv, ::BlockType const& type, int want, int skipSlot = -1);

[[nodiscard]] bool isContainerStack(::ItemStackBase const& stack);

// 潜影盒内容会变化，每次读取当前 NBT。
[[nodiscard]] int countInContainer(::ItemStackBase const& stack, ::BlockType const& type);

class ShulkerMaterialIndex {
public:
    explicit ShulkerMaterialIndex(::Inventory& inventory) : mInventory(inventory) {}

    [[nodiscard]] int findSlot(::BlockType const& type);
    [[nodiscard]] ::ItemStack extractOne(::BlockType const& type, int slot);
    void invalidate();

private:
    struct Slot {
        int index;
        int remaining;
    };

    void build();
    [[nodiscard]] Slot* firstSlot(::BlockType const& type);

    ::Inventory& mInventory;
    std::unordered_map<std::string, std::vector<Slot>> mSlots;
    bool mBuilt{};
};

enum class EquipResult { Ready, Changed, Missing, NoSpace };
enum class HotbarSelection { KeepCurrent, PreferMatching };

[[nodiscard]] EquipResult equipPlacementItem(
    ::Player& player,
    ::Block const& target,
    ShulkerMaterialIndex& shulkers,
    HotbarSelection selection,
    bool creativeSupply
);

[[nodiscard]] bool isFluidType(::BlockType const& type);

// 默认允许替换空气、流体及内置白名单，配置可以追加。
[[nodiscard]] bool isReplaceableForPrint(::Block const& block, std::string_view const* extra, unsigned extraCount);

} // namespace litematicabe::core::place
