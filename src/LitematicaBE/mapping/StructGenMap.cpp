#include "LitematicaBE/mapping/StructGenMap.h"

#if (defined(LITEMATICABE_WITH_STRUCTGEN) && LITEMATICABE_WITH_STRUCTGEN) \
    || (defined(LITEMATICABE_PISTON_AB) && LITEMATICABE_PISTON_AB)

#include "structgen.h"

#include "ll/api/mod/NativeMod.h"

#include <unordered_map>
#include <utility>
#include <vector>

namespace litematicabe::mapping {

namespace {

constexpr std::string_view kNamespace = "minecraft:";

std::string stripMinecraftNamespace(std::string_view name) {
    return std::string{name.starts_with(kNamespace) ? name.substr(kNamespace.size()) : name};
}

std::string namespacedJavaState(std::string_view stateText) {
    if (stateNameOf(stateText).find(':') != std::string_view::npos) return std::string{stateText};
    return std::string{kNamespace} + std::string{stateText};
}

// Java 的 `piston_head[type=sticky]` 对应 Bedrock 的 sticky_piston_arm_collision。
// StructGen 的 nameMap 是单值表，只能在调用侧按 `type` 分流。
bool isStickyArm(std::string_view javaStateText) {
    for (auto const& [key, value] : parseStatePairs(stateBodyOf(javaStateText))) {
        if (key == "type") {
            return value == "sticky";
        }
    }
    return false;
}

} // namespace

struct StructGenMap::Impl {
    ::structgen::BlockMap map;
    std::unordered_map<std::string, Result> paletteCache;
};

StructGenMap::StructGenMap() : mImpl(std::make_unique<Impl>()) {}

StructGenMap::~StructGenMap() = default;

StructGenMap& StructGenMap::getInstance() {
    static StructGenMap instance;
    return instance;
}

bool StructGenMap::ensureLoaded() {
    if (mTried) {
        return mReady;
    }
    mTried = true;

    auto mod = ::ll::mod::NativeMod::current();
    if (!mod) {
        mError = "拿不到模组目录";
        return false;
    }

    auto const dir = mod->getModDir() / "data" / "structgen" / "blockmap";
    std::string message;
    if (!mImpl->map.load(dir / "blockmap.json", message)) {
        mError = message.empty() ? "blockmap.json 加载失败" : message;
        return false;
    }

    mReady = true;
    return true;
}

std::optional<StructGenMap::Result> StructGenMap::map(std::string_view javaStateText) {
    if (!ensureLoaded()) {
        return std::nullopt;
    }

    auto key = namespacedJavaState(javaStateText);
    auto& cache = mImpl->paletteCache;
    if (auto const hit = cache.find(key); hit != cache.end()) return hit->second;
    auto const raw = mImpl->map.mapStateString(key);

    Result out;
    switch (raw.kind) {
    case ::structgen::BlockKind::Mapped:
        out.kind = Kind::Mapped;
        break;
    case ::structgen::BlockKind::Filtered:
        out.kind = Kind::Filtered;
        break;
    case ::structgen::BlockKind::Dropped:
        out.kind = Kind::Dropped;
        break;
    case ::structgen::BlockKind::Unmapped:
    default:
        out.kind = Kind::Unmapped;
        break;
    }

    if (out.kind != Kind::Mapped) {
        cache.emplace(std::move(key), out);
        return out;
    }

    out.name = stripMinecraftNamespace(raw.name);
    out.states.reserve(raw.states.size());
    for (auto const& state : raw.states) {
        out.states.emplace_back(state.key, state.value);
    }

    // 实际双半砖仍有固定的 vertical_half 排列；SG 换名后清空了状态。
    if (out.states.empty() && (out.name.ends_with("_double_slab") || out.name.starts_with("double_stone_slab"))) {
        out.states.emplace_back("minecraft:vertical_half", "bottom");
    }
    // 26.60 的炉火是独立 ID；SDK 的条件换名暂只支持双半砖。
    if (out.name == "furnace" || out.name == "blast_furnace" || out.name == "smoker") {
        for (auto const& [property, value] : parseStatePairs(stateBodyOf(javaStateText))) {
            if (property == "lit" && value == "true") {
                out.name.insert(0, "lit_");
                break;
            }
        }
    }
    if (out.name == "piston_arm_collision" && isStickyArm(javaStateText)) {
        out.name = "sticky_piston_arm_collision";
    }

    cache.emplace(std::move(key), out);
    return out;
}

std::size_t StructGenMap::nameCount() const noexcept { return mImpl->map.nameCount(); }

std::size_t StructGenMap::familyCount() const noexcept { return mImpl->map.familyCount(); }

std::size_t StructGenMap::ruleCount() const noexcept { return mImpl->map.ruleCount(); }

} // namespace litematicabe::mapping

#else

// 未链接 StructGen 的构建保持兼容实现。
namespace litematicabe::mapping {

struct StructGenMap::Impl {};

StructGenMap::StructGenMap() : mError("此构建未链接 StructGen") {}

StructGenMap::~StructGenMap() = default;

StructGenMap& StructGenMap::getInstance() {
    static StructGenMap instance;
    return instance;
}

bool StructGenMap::ensureLoaded() { return false; }

std::optional<StructGenMap::Result> StructGenMap::map(std::string_view) { return std::nullopt; }

std::size_t StructGenMap::nameCount() const noexcept { return 0; }

std::size_t StructGenMap::familyCount() const noexcept { return 0; }

std::size_t StructGenMap::ruleCount() const noexcept { return 0; }

} // namespace litematicabe::mapping

#endif
