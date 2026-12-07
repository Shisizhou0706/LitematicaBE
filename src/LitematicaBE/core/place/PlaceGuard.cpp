#include "LitematicaBE/core/place/PlaceGuard.h"

#include "mc/deps/nbt/ByteTag.h"
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/nbt/ListTag.h"
#include "mc/deps/nbt/StringTag.h"
#include "mc/deps/nbt/Tag.h"
#include "mc/deps/nbt/UniqueTagPtr.h"
#include "mc/world/actor/player/Inventory.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/ItemStackBase.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockType.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace litematicabe::core::place {

namespace {

bool nameHas(std::string_view haystack, std::string_view needle) {
    return haystack.find(needle) != std::string_view::npos;
}

std::unordered_map<::BlockType const*, RiskBits> gRiskCache;

RiskBits computeRisk(::BlockType const& type) {
    RiskBits bits;

    auto const& name = type.getTypeName();

    if (nameHas(name, "water") || nameHas(name, "lava") || nameHas(name, "flowing")) {
        bits.fluid = true;
    }

    // 逐格改写多格方块会留下不匹配的另一半。
    if (nameHas(name, "door") || name == "minecraft:bed" || nameHas(name, "double_plant")) {
        bits.multiblock = true;
    }
    if (name == "minecraft:tall_grass" || name == "minecraft:large_fern" || name == "minecraft:sunflower"
        || name == "minecraft:lilac" || name == "minecraft:rose_bush" || name == "minecraft:peony") {
        bits.multiblock = true;
    }

    return bits;
}

// 玩家常用的装饰不默认覆盖，可在 extraReplaceable 中追加。
constexpr std::string_view kReplaceable[] = {
    "minecraft:short_grass",    "minecraft:grass",          "minecraft:tallgrass",
    "minecraft:fern",           "minecraft:large_fern",     "minecraft:double_plant",
    "minecraft:snow_layer",     "minecraft:deadbush",       "minecraft:seagrass",
    "minecraft:kelp",           "minecraft:kelp_top",       "minecraft:fire",
    "minecraft:soul_fire",      "minecraft:structure_void", "minecraft:light_block",
    "minecraft:brown_mushroom", "minecraft:red_mushroom",   "minecraft:mushroom",
    "minecraft:cave_vines",     "minecraft:glow_lichen",    "minecraft:short_dry_grass",
    "minecraft:tall_dry_grass", "minecraft:bush",           "minecraft:firefly_bush",
    "minecraft:leaf_litter",    "minecraft:wildflowers",    "minecraft:pale_moss_carpet",
};

} // namespace

// 潜影盒的物品列表保存在物品 NBT 中，兼容工具写出的 BlockEntityTag。
// 写入内容须保存在物品的 tag 中，根级 Items 会被引擎忽略。

namespace {

::ListTag const* containerItemsOf(::CompoundTag const* root) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->contains("Items", ::Tag::Type::List)) {
        return &root->at("Items").get<::ListTag>();
    }
    if (root->contains("BlockEntityTag", ::Tag::Type::Compound)) {
        auto const& inner = root->at("BlockEntityTag").get<::CompoundTag>();
        if (inner.contains("Items", ::Tag::Type::List)) {
            return &inner.at("Items").get<::ListTag>();
        }
    }
    return nullptr;
}

::ListTag* mutableContainerItemsOf(::CompoundTag* root) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->contains("Items", ::Tag::Type::List)) {
        return &root->at("Items").get<::ListTag>();
    }
    if (root->contains("BlockEntityTag", ::Tag::Type::Compound)) {
        auto& inner = root->at("BlockEntityTag").get<::CompoundTag>();
        if (inner.contains("Items", ::Tag::Type::List)) {
            return &inner.at("Items").get<::ListTag>();
        }
    }
    return nullptr;
}

::CompoundTag const* asEntry(::UniqueTagPtr const& tag) {
    if (!tag || tag->getId() != ::Tag::Type::Compound) {
        return nullptr;
    }
    return static_cast<::CompoundTag const*>(tag.get());
}

::CompoundTag* asMutableEntry(::UniqueTagPtr const& tag) { return const_cast<::CompoundTag*>(asEntry(tag)); }

// 兼容工具写出的 id，基岩原生字段是 Name。
std::string_view entryName(::CompoundTag const& entry) {
    if (entry.contains("Name", ::Tag::Type::String)) {
        return entry.at("Name").get<::StringTag>();
    }
    if (entry.contains("id", ::Tag::Type::String)) {
        return entry.at("id").get<::StringTag>();
    }
    return {};
}

// 原生数量用 Byte，同时兼容 Short 和 Int。
int entryCount(::CompoundTag const& entry) {
    if (entry.contains("Count", ::Tag::Type::Byte)) {
        return static_cast<int>(entry.at("Count").get<::ByteTag>());
    }
    if (entry.contains("Count", ::Tag::Type::Short)) {
        return static_cast<int>(entry.at("Count").get<::ShortTag>());
    }
    if (entry.contains("Count", ::Tag::Type::Int)) {
        return static_cast<int>(entry.at("Count").get<::IntTag>());
    }
    return 0;
}

// 基岩版没有容器物品标记，按方块类型名判断。
bool isShulkerStack(::ItemStackBase const& stack) {
    if (stack.isNull() || stack.mCount == 0 || stack.mUserData == nullptr) {
        return false;
    }
    auto const* item = stack.mItem.get();
    if (item == nullptr) {
        return false;
    }
    auto const* type = item->mBlockType;
    return type != nullptr && nameHas(type->getTypeName(), "shulker_box");
}

// 在 NBT 副本上扣除物品，成功后再整体写回。
int takeFromContainer(::ItemStackBase& stack, ::BlockType const& type, int want) {
    if (want <= 0 || !isShulkerStack(stack)) {
        return 0;
    }

    auto                           cloned = stack.mUserData->copy();
    std::unique_ptr<::CompoundTag> owned{static_cast<::CompoundTag*>(cloned.release())};
    if (owned == nullptr) {
        return 0;
    }

    ::ListTag* list = mutableContainerItemsOf(owned.get());
    if (list == nullptr) {
        return 0;
    }

    auto const& wantName  = type.getTypeName();
    int         remaining = want;

    for (std::size_t i = 0; i < list->size() && remaining > 0;) {
        auto* entry = asMutableEntry((*list)[i]);
        if (entry == nullptr || entryName(*entry) != wantName) {
            ++i;
            continue;
        }
        int const have = entryCount(*entry);
        if (have <= 0) {
            ++i;
            continue;
        }
        int const take = std::min(remaining, have);
        if (take >= have) {
            list->erase(list->begin() + static_cast<std::ptrdiff_t>(i)); // 扣空就整项移除
        } else {
            entry->at("Count") = ::ByteTag(static_cast<schar>(have - take));
            ++i;
        }
        remaining -= take;
    }

    int const taken = want - remaining;
    if (taken <= 0) {
        return 0;
    }
    stack.setUserData(std::move(owned));
    return taken;
}

} // namespace

RiskBits const& riskBitsOf(::BlockType const& type) {
    if (auto const it = gRiskCache.find(&type); it != gRiskCache.end()) {
        return it->second;
    }
    return gRiskCache.emplace(&type, computeRisk(type)).first->second;
}

bool isRiskyType(::BlockType const& type, RiskFilter filter) {
    auto const& bits = riskBitsOf(type);
    return (filter.multiblock && bits.multiblock) || (filter.fluid && bits.fluid);
}

bool isFluidType(::BlockType const& type) { return riskBitsOf(type).fluid; }

bool stackIsBlockType(::ItemStackBase const& stack, ::BlockType const& type) {
    if (stack.isNull() || stack.mCount == 0) {
        return false;
    }
    if (stack.mBlock != nullptr && &stack.mBlock->getBlockType() == &type) {
        return true;
    }
    auto const* item = stack.mItem.get();
    return item != nullptr && item->mBlockType == &type;
}

int findBlockItemSlot(::Inventory& inv, ::BlockType const& type, int preferSlot) {
    int const size = inv.getContainerSize();

    if (preferSlot >= 0 && preferSlot < size && stackIsBlockType(inv.getItem(preferSlot), type)) {
        return preferSlot;
    }
    for (int i = 0; i < size; ++i) {
        if (i == preferSlot) {
            continue;
        }
        if (stackIsBlockType(inv.getItem(i), type)) {
            return i;
        }
    }
    return -1;
}

int countBlockItem(::Inventory& inv, ::BlockType const& type, int skipSlot) {
    int const size  = inv.getContainerSize();
    int       total = 0;
    for (int i = 0; i < size; ++i) {
        if (i == skipSlot) {
            continue;
        }
        auto const& stack = inv.getItem(i);
        if (stackIsBlockType(stack, type)) {
            total += static_cast<int>(stack.mCount);
            continue;
        }
        total += countInContainer(stack, type);
    }
    return total;
}

bool isContainerStack(::ItemStackBase const& stack) { return isShulkerStack(stack); }

int countInContainer(::ItemStackBase const& stack, ::BlockType const& type) {
    if (!isShulkerStack(stack)) {
        return 0;
    }
    auto const* list = containerItemsOf(stack.mUserData.get());
    if (list == nullptr) {
        return 0;
    }

    auto const& wantName = type.getTypeName();
    int         total    = 0;
    for (std::size_t i = 0; i < list->size(); ++i) {
        auto const* entry = asEntry((*list)[i]);
        if (entry == nullptr || entryName(*entry) != wantName) {
            continue;
        }
        total += entryCount(*entry);
    }
    return total;
}

int takeBlockItem(::Inventory& inv, ::BlockType const& type, int want, int skipSlot) {
    if (want <= 0) {
        return 0;
    }
    int const size      = inv.getContainerSize();
    int       remaining = want;

    for (int i = 0; i < size && remaining > 0; ++i) {
        if (i == skipSlot) {
            continue;
        }
        auto const& stack = inv.getItem(i);
        if (!stackIsBlockType(stack, type)) {
            continue;
        }
        int const have = static_cast<int>(stack.mCount);
        int const take = std::min(remaining, have);
        if (take >= have) {
            inv.removeItem(i, take);
        } else {
            const_cast<::ItemStack&>(stack).mCount = static_cast<uchar>(have - take);
        }
        remaining -= take;
    }

    for (int i = 0; i < size && remaining > 0; ++i) {
        if (i == skipSlot) {
            continue;
        }
        auto const& stack = inv.getItem(i);
        if (!isShulkerStack(stack)) {
            continue;
        }
        remaining -= takeFromContainer(const_cast<::ItemStack&>(stack), type, remaining);
    }

    return want - remaining;
}

bool isReplaceableForPrint(::Block const& block, std::string_view const* extra, unsigned extraCount) {
    if (block.isAir()) {
        return true;
    }

    auto const& type = block.getBlockType();
    if (isFluidType(type)) {
        return true;
    }

    auto const& name = type.getTypeName();
    for (auto const& candidate : kReplaceable) {
        if (name == candidate) {
            return true;
        }
    }
    for (unsigned i = 0; i < extraCount; ++i) {
        if (extra[i].empty()) {
            continue;
        }
        if (name == extra[i]) {
            return true;
        }
    }
    return false;
}

} // namespace litematicabe::core::place
