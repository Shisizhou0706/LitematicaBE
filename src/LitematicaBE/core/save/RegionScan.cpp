#include "LitematicaBE/core/save/RegionScan.h"

#include "LitematicaBE/core/nbt/NbtWriter.h"
#include "LitematicaBE/core/schematic/LitematicFile.h" // isAirOrVoid

#include "mc/deps/nbt/ByteArrayTag.h"
#include "mc/deps/nbt/ByteTag.h"
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/nbt/CompoundTagVariant.h"
#include "mc/deps/nbt/DoubleTag.h"
#include "mc/deps/nbt/FloatTag.h"
#include "mc/deps/nbt/Int64Tag.h"
#include "mc/deps/nbt/IntArrayTag.h"
#include "mc/deps/nbt/IntTag.h"
#include "mc/deps/nbt/ListTag.h"
#include "mc/deps/nbt/ShortTag.h"
#include "mc/deps/nbt/StringTag.h"
#include "mc/deps/nbt/Tag.h"

#include "mc/world/item/SaveContext.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ChunkPos.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/actor/BlockActor.h"
#include "mc/world/level/chunk/ChunkSource.h"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>

namespace litematicabe::core::save {

namespace {

namespace nb = litematicabe::core::nbt;

// 基岩版世界高度：超出的 y 不去 `getBlock`（那些格按空气处理）。
constexpr std::int32_t kMinY = -64;
constexpr std::int32_t kMaxY = 320;

// BDS 的 Tag → 本项目的 Tag 树（写方块实体 NBT 用）。
nb::TagPtr convertTag(::Tag const& tag) {
    switch (tag.getId()) {
    case ::Tag::Byte:
        return nb::makeByte(tag.as<::ByteTag>().data);
    case ::Tag::Short:
        return nb::makeShort(tag.as<::ShortTag>().data);
    case ::Tag::Int:
        return nb::makeInt(tag.as<::IntTag>().data);
    case ::Tag::Int64:
        return nb::makeLong(tag.as<::Int64Tag>().data);
    case ::Tag::Float:
        return nb::makeFloat(tag.as<::FloatTag>().data);
    case ::Tag::Double:
        return nb::makeDouble(tag.as<::DoubleTag>().data);
    case ::Tag::ByteArray: {
        auto const& array = tag.as<::ByteArrayTag>();
        std::vector<std::uint8_t> bytes;
        bytes.reserve(array.size());
        for (auto const value : array) {
            bytes.push_back(static_cast<std::uint8_t>(value));
        }
        return nb::makeByteArray(std::move(bytes));
    }
    case ::Tag::String:
        return nb::makeString(static_cast<std::string const&>(tag.as<::StringTag>()));
    case ::Tag::List: {
        auto const& list = tag.as<::ListTag>();
        auto        out  = nb::makeList(static_cast<nb::TagType>(static_cast<std::uint8_t>(list.mType)));
        out->list.reserve(list.size());
        for (auto const& item : list) {
            if (!item) {
                continue;
            }
            out->list.push_back(convertTag(*item));
        }
        return out;
    }
    case ::Tag::Compound: {
        auto const& compound = tag.as<::CompoundTag>();
        auto        out      = nb::makeCompound();
        for (auto const& [key, variant] : compound.mTags) {
            auto child = convertTag(variant.get());
            if (child) {
                out->compound.emplace(key, std::move(child));
            }
        }
        return out;
    }
    case ::Tag::IntArray: {
        auto const& array = tag.as<::IntArrayTag>();
        std::vector<std::int32_t> values;
        values.reserve(array.size());
        for (auto const value : array) {
            values.push_back(value);
        }
        return nb::makeIntArray(std::move(values));
    }
    case ::Tag::End:
    default:
        return nullptr;
    }
}

// 方块实体：读出来转成本项目的 NBT 树；没有实体或读失败返回空。
nb::TagPtr readBlockEntity(::BlockSource& source, ::BlockPos const& pos, ScanStats& stats) {
    auto const* actor = source.getBlockEntity(pos);
    if (actor == nullptr) {
        return nullptr;
    }

    ::CompoundTag tag;
    ::SaveContext context{};
    context.mSaveUseCase = ::SaveContext::SaveUseCase::SaveToDisk;
    if (!actor->save(tag, context)) {
        return nullptr;
    }
    if (tag.empty()) {
        return nullptr;
    }

    auto converted = convertTag(tag);
    if (converted) {
        ++stats.entities;
    }
    return converted;
}

// 注册表内同一排列的 Block 对象不可变；按地址缓存，避免散列碰撞合并不同状态。
using PaletteCache = std::unordered_map<::Block const*, std::int32_t>;

bool captureIndex(::Block const& block, RegionScan& scan, PaletteCache& cache, std::int32_t& out) {
    if (auto const it = cache.find(&block); it != cache.end()) {
        out = it->second;
        return true;
    }
    PaletteSlot slot;
    if (!captureBlockState(block, slot)) {
        scan.stats.error = "无法完整读取 mSerializationId：" + block.getTypeName();
        return false;
    }
    out = -1;
    if (!schematic::isAirOrVoid(slot.name)) {
        out = static_cast<std::int32_t>(scan.palette.size());
        scan.palette.push_back(std::move(slot));
    }
    cache.emplace(&block, out);
    return true;
}

bool scanCells(::BlockSource& source, selection::Box const& box, ScanOptions const& options, RegionScan& out) {
    PaletteCache cache;
    for (std::int32_t y = box.minY; y <= box.maxY; ++y) {
        if (y < kMinY || y >= kMaxY) continue;
        for (std::int32_t z = box.minZ; z <= box.maxZ; ++z) {
            for (std::int32_t x = box.minX; x <= box.maxX; ++x) {
                ++out.stats.scanned;
                ::BlockPos const pos{x, y, z};
                auto const at = out.gridIndex(x - box.minX, y - box.minY, z - box.minZ);
                if (!captureIndex(source.getBlock(pos), out, cache, out.grid[at])) return false;
                bool hasLiquid = false;
                if (!out.liquids.empty()) {
                    if (!captureIndex(source.getExtraBlock(pos), out, cache, out.liquids[at])) return false;
                    hasLiquid = out.liquids[at] >= 0;
                    if (hasLiquid) ++out.stats.liquidCells;
                }
                if (out.grid[at] < 0 && !hasLiquid) continue;
                ++out.stats.nonAir;
                if (options.includeBlockEntities && out.grid[at] >= 0) {
                    if (auto tag = readBlockEntity(source, pos, out.stats)) {
                        out.blockEntities.emplace_back(at, std::move(tag));
                    }
                }
            }
        }
    }
    return true;
}

} // namespace

bool RegionScan::indexOf(std::int32_t wx, std::int32_t wy, std::int32_t wz, std::uint64_t& out) const {
    auto const x = wx - originX;
    auto const y = wy - originY;
    auto const z = wz - originZ;
    if (x < 0 || y < 0 || z < 0 || x >= sizeX || y >= sizeY || z >= sizeZ) {
        return false;
    }
    out = gridIndex(x, y, z);
    return true;
}

bool captureBlockState(::Block const& block, PaletteSlot& out) {
    auto const& serialized = *block.mSerializationId;
    auto const name = serialized.mTags.find("name");
    auto const states = serialized.mTags.find("states");
    if (name == serialized.mTags.end() || !name->second.hold<::StringTag>()
        || states == serialized.mTags.end() || !states->second.hold<::CompoundTag>()) {
        return false;
    }
    PaletteSlot slot;
    slot.name = static_cast<std::string const&>(name->second.get<::StringTag>());
    if (slot.name.empty()) return false;
    auto const& original = states->second.get<::CompoundTag>();
    if (!original.empty()) slot.typedStates = nb::makeCompound();
    for (auto const& [key, value] : original.mTags) {
        switch (value.getId()) {
        case ::Tag::Byte:
        case ::Tag::Short:
        case ::Tag::Int:
        case ::Tag::Int64:
        case ::Tag::Float:
        case ::Tag::Double:
        case ::Tag::String:
            nb::put(*slot.typedStates, key, convertTag(value.get()));
            break;
        default:
            return false; // 非标量不能悄悄写成另一种状态。
        }
    }
    out = std::move(slot);
    return true;
}

std::vector<StateValue> stateValues(PaletteSlot const& slot) {
    std::vector<StateValue> out;
    if (!slot.typedStates) return out;
    out.reserve(slot.typedStates->compound.size());
    for (auto const& [key, value] : slot.typedStates->compound) {
        std::string text;
        switch (value->type) {
        case nb::TagType::String:
            text = value->stringValue;
            break;
        case nb::TagType::Float:
        case nb::TagType::Double: {
            char buffer[48]{};
            std::snprintf(buffer, sizeof(buffer), "%.*g", std::numeric_limits<double>::max_digits10, value->doubleValue);
            text = buffer;
            break;
        }
        default:
            text = std::to_string(value->intValue);
            break;
        }
        out.push_back(StateValue{key, std::move(text), static_cast<std::uint8_t>(value->type)});
    }
    std::sort(out.begin(), out.end(), [](auto const& a, auto const& b) { return a.key < b.key; });
    return out;
}

bool scanRegion(::BlockSource& source, selection::Box const& box, ScanOptions const& options, RegionScan& out) {
    out = RegionScan{};
    out.dimid   = box.dimid;
    out.originX = box.minX;
    out.originY = box.minY;
    out.originZ = box.minZ;
    out.sizeX   = box.width();
    out.sizeY   = box.height();
    out.sizeZ   = box.depth();

    if (out.sizeX <= 0 || out.sizeY <= 0 || out.sizeZ <= 0) {
        out.stats.error = "选区尺寸非法（宽/高/深必须为正）";
        return false;
    }
    auto const volume = out.volume();
    if (options.maxBlocks > 0 && volume > options.maxBlocks) {
        out.stats.error = "选区超过单次上限（" + std::to_string(volume) + " 格 > " + std::to_string(options.maxBlocks)
                        + " 格）";
        return false;
    }

    // 0 号固定 air：两种格式的调色板都靠这个下标表示"空"。
    PaletteSlot air;
    air.name = "minecraft:air";
    out.palette.push_back(std::move(air));
    out.grid.assign(static_cast<std::size_t>(volume), -1);
    if (options.includeLiquidLayer) out.liquids.assign(out.grid.size(), -1);

    // ── 区块预加载 ──
    // BDS 对未加载区块的读会给出空气（不报错），不拉起来就会导出一堆洞。
    auto& chunks    = source.getChunkSource();
    auto const minCx = box.minX >> 4;
    auto const maxCx = box.maxX >> 4;
    auto const minCz = box.minZ >> 4;
    auto const maxCz = box.maxZ >> 4;
    for (auto cx = minCx; cx <= maxCx; ++cx) {
        for (auto cz = minCz; cz <= maxCz; ++cz) {
            auto chunk = chunks.$getOrLoadChunk(::ChunkPos{cx, cz}, ::ChunkSource::LoadMode::None, false);
            if (chunk) {
                ++out.stats.loadedChunks;
            } else {
                ++out.stats.failedChunks;
            }
        }
    }

    if (!scanCells(source, box, options, out)) return false;

    out.stats.paletteSize = out.palette.size();
    if (out.stats.nonAir == 0) {
        out.stats.error = "选区内没有非空气方块";
        return false;
    }
    return true;
}

} // namespace litematicabe::core::save
