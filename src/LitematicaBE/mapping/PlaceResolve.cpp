#include "LitematicaBE/mapping/PlaceResolve.h"

#include "LitematicaBE/mapping/PlaceRegistry.h"
#include "LitematicaBE/mapping/StructGenMap.h"

#include <utility>

namespace litematicabe::mapping {
namespace {

using detail::withNamespace;

std::string stripNamespace(std::string_view name) {
    auto const pos = name.find(':');
    return pos == std::string_view::npos ? std::string{name} : std::string{name.substr(pos + 1)};
}

std::string qualifiedJavaName(std::string_view stateText) { return withNamespace(stateNameOf(stateText)); }

std::string cacheKey(std::string_view stateText, bool isBedrock) {
    std::string key{stateText};
    key.push_back(isBedrock ? '\x02' : '\x01');
    return key;
}

struct SharedResolution {
    PlaceResolve::Result result;
    std::string          reason;
};

SharedResolution resolveShared(std::string_view stateText) {
    auto& mapper = StructGenMap::getInstance();
    auto const converted = mapper.map(stateText);
    using Kind = StructGenMap::Kind;
    using Precision = PlaceResolve::Precision;

    if (!converted) return {{}, "StructGen 不可用：" + mapper.lastError()};
    switch (converted->kind) {
    case Kind::Filtered: return {{}, "StructGen 已过滤"};
    case Kind::Dropped: return {{}, "StructGen 已丢弃"};
    case Kind::Unmapped: return {{}, "StructGen 无映射"};
    case Kind::Mapped: break;
    }

    auto const name = withNamespace(converted->name);
    bool const hadSourceStates = !stateBodyOf(stateText).empty();
    if (auto const* block = detail::lookupJavaTarget(name, converted->states, hadSourceStates)) {
        auto const precision = name == qualifiedJavaName(stateText) ? Precision::Exact : Precision::Mapped;
        return {{block, precision, detail::javaTargetText(*block, name, converted->states), true}, {}};
    }
    return {{}, "StructGen 目标未通过注册表验证：" + buildStateText(name, converted->states)};
}

} // namespace

PlaceResolve& PlaceResolve::getInstance() {
    static PlaceResolve instance;
    return instance;
}

bool PlaceResolve::ensureLoaded() { return StructGenMap::getInstance().ensureLoaded(); }

std::string const& PlaceResolve::lastError() const { return StructGenMap::getInstance().lastError(); }

void PlaceResolve::clear() { mCache.clear(); }

PlaceResolve::Result PlaceResolve::resolve(std::string_view stateText, bool isBedrock) {
    auto key = cacheKey(stateText, isBedrock);
    if (auto const it = mCache.find(key); it != mCache.end()) return it->second;

    Result result;
    if (isBedrock) {
        auto const name = withNamespace(stateNameOf(stateText));
        auto const states = parseStatePairs(stateBodyOf(stateText));
        // 原生结构调色板必须命中完整排列；不能用默认态补齐缺失属性。
        if (auto const* block = detail::lookupBedrockTarget(name, states)) {
            result = {block, Precision::Exact, detail::javaTargetText(*block, name, states), true};
        }
    } else {
        result = resolveShared(stateText).result;
    }

    switch (result.precision) {
    case Precision::Exact: ++mStats.exact; break;
    case Precision::Mapped: ++mStats.mapped; break;
    case Precision::Default: ++mStats.defaulted; break;
    case Precision::Failed: ++mStats.failed; break;
    }
    mCache.emplace(std::move(key), result);
    return result;
}

std::string PlaceResolve::explain(std::string_view stateText, bool isBedrock) {
    auto const bare = stripNamespace(stateNameOf(stateText));
    if (isBedrock) {
        auto const result = resolve(stateText, true);
        if (result.block) return result.sample;
        return "基岩注册表未找到完全匹配的方块状态：" + std::string(stateText);
    }

    auto const shared = resolveShared(stateText);
    if (shared.result.block) return bare + " → StructGen: " + shared.result.sample;
    return bare + " → " + shared.reason;
}

PlaceResolve::Stats PlaceResolve::stats() const {
    auto s = mStats;
    s.cached = mCache.size();
    return s;
}

} // namespace litematicabe::mapping
