#include "LitematicaBE/mapping/PlaceResolve.h"

#include "LitematicaBE/mapping/PlaceRegistry.h"

#include <utility>

namespace litematicabe::mapping {
namespace {

using detail::withNamespace;

std::string stripNamespace(std::string_view name) {
    auto const pos = name.find(':');
    return pos == std::string_view::npos ? std::string{name} : std::string{name.substr(pos + 1)};
}

std::string cacheKey(std::string_view stateText, bool isBedrock) {
    std::string key{stateText};
    key.push_back(isBedrock ? '\x02' : '\x01');
    return key;
}

} // namespace

PlaceResolve& PlaceResolve::getInstance() {
    static PlaceResolve instance;
    return instance;
}

bool PlaceResolve::ensureLoaded() { return JavaBlockMap::getInstance().loaded(); }

std::string const& PlaceResolve::lastError() const { return JavaBlockMap::getInstance().lastError(); }

void PlaceResolve::clear() { mCache.clear(); }

PlaceResolve::Result PlaceResolve::resolve(std::string_view stateText, bool isBedrock) {
    auto key = cacheKey(stateText, isBedrock);
    if (auto const it = mCache.find(key); it != mCache.end()) return it->second;

    auto const name = withNamespace(stateNameOf(stateText));
    auto const states = parseStatePairs(stateBodyOf(stateText));
    auto result = isBedrock ? resolve(BedrockBlockState{name, states})
        : resolve(JavaBlockMap::getInstance().map(name, states), name, !states.empty());
    mCache.emplace(std::move(key), result);
    return result;
}

PlaceResolve::Result PlaceResolve::resolve(BedrockBlockState const& state) {
    auto const name = withNamespace(state.name);
    if (auto const* block = detail::lookupBedrockTarget(name, state.states)) {
        return record({block, Precision::Exact, detail::javaTargetText(*block, name, state.states), true});
    }
    return record({.failure = "基岩注册表未找到完全匹配的方块状态"});
}

PlaceResolve::Result PlaceResolve::resolve(
    JavaBlockMap::Result const& state, std::string_view sourceName, bool hadSourceStates
) {
    using Kind = JavaBlockMap::Kind;
    switch (state.kind) {
    case Kind::Unavailable: return record({.failure = "Java 方块映射不可用：" + lastError()});
    case Kind::Filtered: return record({.failure = "Java 方块已过滤"});
    case Kind::Dropped: return record({.failure = "Java 方块已丢弃"});
    case Kind::Unmapped: return record({.failure = "Java 方块无映射"});
    case Kind::Mapped: break;
    }
    auto const& [name, states] = state.primary;
    if (auto const* block = detail::lookupJavaTarget(name, states, hadSourceStates)) {
        auto const precision = name == withNamespace(sourceName) ? Precision::Exact : Precision::Mapped;
        return record({block, precision, detail::javaTargetText(*block, name, states), true});
    }
    return record({.failure = "映射目标未通过基岩注册表验证：" + buildStateText(name, states)});
}

PlaceResolve::Result PlaceResolve::record(Result result) {
    switch (result.precision) {
    case Precision::Exact: ++mStats.exact; break;
    case Precision::Mapped: ++mStats.mapped; break;
    case Precision::Default: ++mStats.defaulted; break;
    case Precision::Failed: ++mStats.failed; break;
    }
    return result;
}

std::string PlaceResolve::explain(std::string_view stateText, bool isBedrock) {
    auto const result = resolve(stateText, isBedrock);
    return result.block ? result.sample : stripNamespace(stateNameOf(stateText)) + " → " + result.failure;
}

PlaceResolve::Stats PlaceResolve::stats() const {
    auto s = mStats;
    s.cached = mCache.size();
    return s;
}

} // namespace litematicabe::mapping
