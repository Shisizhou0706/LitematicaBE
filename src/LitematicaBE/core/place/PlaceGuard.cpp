#include "LitematicaBE/core/place/PlaceGuard.h"
#include "LitematicaBE/mapping/RedstonePlacement.h"

#include "mc/deps/nbt/ByteTag.h"
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/nbt/IntTag.h"
#include "mc/deps/nbt/ListTag.h"
#include "mc/deps/nbt/StringTag.h"
#include "mc/deps/nbt/Tag.h"
#include "mc/deps/nbt/UniqueTagPtr.h"
#include "mc/world/actor/player/Inventory.h"
#include "mc/world/actor/player/Player.h"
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

std::string_view entryMaterialName(::CompoundTag const& entry) {
    return mapping::redstonePlacementItemName(entryName(entry));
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

    auto const* items = containerItemsOf(stack.mUserData.get());
    if (items == nullptr) return 0;

    auto const wantName = mapping::redstonePlacementItemName(type.getTypeName());
    std::size_t first = 0;
    for (; first < items->size(); ++first) {
        auto const* entry = asEntry((*items)[first]);
        if (entry && entryMaterialName(*entry) == wantName && entryCount(*entry) > 0) break;
    }
    if (first == items->size()) return 0;

    auto                           cloned = stack.mUserData->copy();
    std::unique_ptr<::CompoundTag> owned{static_cast<::CompoundTag*>(cloned.release())};
    if (owned == nullptr) {
        return 0;
    }

    ::ListTag* list = mutableContainerItemsOf(owned.get());
    if (list == nullptr) {
        return 0;
    }

    int         remaining = want;

    for (std::size_t i = first; i < list->size() && remaining > 0;) {
        auto* entry = asMutableEntry((*list)[i]);
        if (entry == nullptr || entryMaterialName(*entry) != wantName) {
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

std::optional<PairPart> pairPart(::Block const& block) {
    std::string_view const name = block.getTypeName();
    bool const bed = name == "minecraft:bed";
    if (!bed && !name.ends_with("_door") && name != "minecraft:double_plant"
        && name != "minecraft:tall_grass" && name != "minecraft:large_fern" && name != "minecraft:sunflower"
        && name != "minecraft:lilac" && name != "minecraft:rose_bush" && name != "minecraft:peony"
        && name != "minecraft:pitcher_plant" && name != "minecraft:small_dripleaf_block") {
        return std::nullopt;
    }
    auto const& nbt = *block.mSerializationId;
    if (!nbt.contains("states", ::Tag::Type::Compound)) return std::nullopt;
    auto const& states = nbt.at("states").get<::CompoundTag>();
    auto const* half = bed ? "head_piece_bit" : "upper_block_bit";
    if (!states.contains(half, ::Tag::Type::Byte)) return std::nullopt;
    bool const secondary = static_cast<int>(states.at(half).get<::ByteTag>()) != 0;
    if (!bed) return PairPart{secondary, 0, 1, 0};
    if (!states.contains("direction", ::Tag::Type::Int)) return std::nullopt;
    switch (static_cast<int>(states.at("direction").get<::IntTag>())) {
    case 0: return PairPart{secondary, 0, 0, 1};
    case 1: return PairPart{secondary, -1, 0, 0};
    case 2: return PairPart{secondary, 0, 0, -1};
    case 3: return PairPart{secondary, 1, 0, 0};
    default: return std::nullopt;
    }
}

bool isFluidType(::BlockType const& type) {
    auto const& name = type.getTypeName();
    return nameHas(name, "water") || nameHas(name, "lava") || nameHas(name, "flowing");
}

bool stackIsBlockType(::ItemStackBase const& stack, ::BlockType const& type) {
    if (stack.isNull() || stack.mCount == 0) {
        return false;
    }
    if (stack.mBlock != nullptr && &stack.mBlock->getBlockType() == &type) {
        return true;
    }
    auto const* item = stack.mItem.get();
    auto const& name = type.getTypeName();
    auto const materialName = mapping::redstonePlacementItemName(name);
    return item != nullptr && (item->mBlockType == &type
        || (name == "minecraft:bed" && stack.getTypeName() == "minecraft:bed")
        || (materialName != name && mapping::redstonePlacementItemName(stack.getTypeName()) == materialName));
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

bool hasBlockItem(::Inventory& inv, ::BlockType const& type, int skipSlot) {
    int const size = inv.getContainerSize();
    for (int i = 0; i < size; ++i) {
        if (i != skipSlot && stackIsBlockType(inv.getItem(i), type)) return true;
    }
    for (int i = 0; i < size; ++i) {
        if (i != skipSlot && countInContainer(inv.getItem(i), type) > 0) return true;
    }
    return false;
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

    auto const wantName = mapping::redstonePlacementItemName(type.getTypeName());
    int         total    = 0;
    for (std::size_t i = 0; i < list->size(); ++i) {
        auto const* entry = asEntry((*list)[i]);
        if (entry == nullptr || entryMaterialName(*entry) != wantName) {
            continue;
        }
        total += std::max(0, entryCount(*entry));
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

void ShulkerMaterialIndex::build() {
    // 倒序建表，扣完 vector 末尾的盒子后，直接取下一个背包槽位。
    for (int i = mInventory.getContainerSize(); i-- > 0;) {
        auto const& stack = mInventory.getItem(i);
        if (!isShulkerStack(stack)) continue;
        auto const* items = containerItemsOf(stack.mUserData.get());
        if (!items) continue;

        for (std::size_t j = 0; j < items->size(); ++j) {
            auto const* entry = asEntry((*items)[j]);
            if (!entry) continue;
            auto const name = entryMaterialName(*entry);
            int const count = entryCount(*entry);
            if (name.empty() || count <= 0) continue;

            auto& slots = mSlots[std::string{name}];
            if (slots.empty() || slots.back().index != i) slots.push_back({i, 0});
            slots.back().remaining += count;
        }
    }
    mBuilt = true;
}

void ShulkerMaterialIndex::invalidate() {
    mSlots.clear();
    mBuilt = false;
}

ShulkerMaterialIndex::Slot* ShulkerMaterialIndex::firstSlot(::BlockType const& type) {
    if (!mBuilt) build();
    auto const it = mSlots.find(std::string{mapping::redstonePlacementItemName(type.getTypeName())});
    return it == mSlots.end() || it->second.empty() ? nullptr : &it->second.back();
}

int ShulkerMaterialIndex::findSlot(::BlockType const& type) {
    auto const* cached = firstSlot(type);
    if (!cached) return -1;
    if (cached->index < mInventory.getContainerSize()
        && countInContainer(mInventory.getItem(cached->index), type) == cached->remaining) {
        return cached->index;
    }

    invalidate();
    auto const* refreshed = firstSlot(type);
    return refreshed ? refreshed->index : -1;
}

::ItemStack ShulkerMaterialIndex::extractOne(::BlockType const& type, int slot) {
    if (slot < 0 || slot != findSlot(type)) return {};

    auto const materialName = mapping::redstonePlacementItemName(type.getTypeName());
    auto const it = mSlots.find(std::string{materialName});
    auto& slots = it->second;
    auto& box = const_cast<::ItemStack&>(mInventory.getItem(slot));
    auto const* entries = containerItemsOf(box.mUserData.get());
    if (!entries) return {};

    for (std::size_t i = 0; i < entries->size(); ++i) {
        auto const* entry = asEntry((*entries)[i]);
        if (!entry || entryMaterialName(*entry) != materialName || entryCount(*entry) <= 0) continue;
        auto tag = *entry;
        tag["Name"] = ::StringTag(std::string{entryName(*entry)});
        tag["Count"] = ::ByteTag(1);
        auto item = ::ItemStack::fromTag(tag);
        if (!stackIsBlockType(item, type) || takeFromContainer(box, type, 1) != 1) return {};
        if (--slots.back().remaining == 0) slots.pop_back();
        return item;
    }
    return {};
}

EquipResult equipPlacementItem(
    ::Player& player,
    ::Block const& target,
    ShulkerMaterialIndex& shulkers,
    HotbarSelection selection,
    bool creativeSupply
) {
    auto& inventory = player.getInventory();
    auto const& type = target.getBlockType();
    constexpr int hotbarSize = 9;
    int const size = inventory.getContainerSize();
    int const selected = player.getSelectedItemSlot();
    if (selected < 0 || selected >= std::min(hotbarSize, size)) return EquipResult::NoSpace;

    int const slot = findBlockItemSlot(inventory, type, selected);
    if (slot == selected) return EquipResult::Ready;
    if (slot >= 0) {
        if (slot < hotbarSize && selection == HotbarSelection::PreferMatching) {
            player.setSelectedSlot(slot);
        } else {
            ::ItemStack previous = inventory.getItem(selected);
            ::ItemStack material = inventory.getItem(slot);
            if (isContainerStack(previous) || isContainerStack(material)) shulkers.invalidate();
            inventory.setItem(slot, previous);
            inventory.setItem(selected, material);
        }
        return EquipResult::Changed;
    }

    int const boxSlot = creativeSupply ? -1 : shulkers.findSlot(type);
    if (!creativeSupply && boxSlot < 0) return EquipResult::Missing;

    // 潜影盒留在原位。若主手有物品，先为它留出一个可写回的空槽。
    int empty = selected;
    if (!inventory.getItem(selected).isNull()) {
        empty = 0;
        while (empty < size && !inventory.getItem(empty).isNull()) ++empty;
        if (empty == size) return EquipResult::NoSpace;
    }

    ::ItemStack material;
    if (creativeSupply) material.reinit(target, 1);
    else material = shulkers.extractOne(type, boxSlot);
    if (!stackIsBlockType(material, type)) return EquipResult::Missing;
    material.serverInitNetId();

    if (empty < hotbarSize && selection == HotbarSelection::PreferMatching) {
        inventory.setItem(empty, material);
        if (empty != selected) player.setSelectedSlot(empty);
    } else {
        if (empty != selected) {
            ::ItemStack previous = inventory.getItem(selected);
            if (isContainerStack(previous)) shulkers.invalidate();
            inventory.setItem(empty, previous);
        }
        inventory.setItem(selected, material);
    }
    return EquipResult::Changed;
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
