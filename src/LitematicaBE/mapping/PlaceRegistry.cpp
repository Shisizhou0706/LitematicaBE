#include "LitematicaBE/mapping/PlaceRegistry.h"
#include "LitematicaBE/mapping/RedstonePlacement.h"

#include "mc/deps/core/string/HashedString.h"
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/world/level/block/Block.h"

#include <algorithm>
#include <charconv>

namespace litematicabe::mapping::detail {
namespace {

constexpr std::string_view kNamespace = "minecraft:";


bool valueMatches(CompoundTagVariant const& actual, std::string_view text) {
    if (actual.hold<StringTag>()) {
        return static_cast<std::string const&>(actual.get<StringTag>()) == text;
    }
    if (actual.hold<ByteTag>()) {
        auto const value = static_cast<int>(actual.get<ByteTag>());
        if (text == "true") return value == 1;
        if (text == "false") return value == 0;
    }
    if (text.empty()) return false;
    int expected{};
    auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), expected);
    if (error != std::errc{} || end != text.data() + text.size()) return false;
    if (actual.hold<ByteTag>()) return static_cast<int>(actual.get<ByteTag>()) == expected;
    return actual.hold<IntTag>() && static_cast<int>(actual.get<IntTag>()) == expected;
}

bool stateMatches(CompoundTag const& actual, std::string const& key, std::string const& value) {
    if (actual.contains(key)) return valueMatches(actual.at(key), value);
    // 只允许标准命名空间的同名写法，不把自定义键降级为同名 vanilla 键。
    std::string alias;
    if (std::string_view{key}.starts_with(kNamespace)) alias = key.substr(kNamespace.size());
    else if (key.find(':') == std::string::npos) alias = std::string{kNamespace} + key;
    return !alias.empty() && actual.contains(alias) && valueMatches(actual.at(alias), value);
}

std::string_view canonicalStateKey(std::string_view key) {
    return key.starts_with(kNamespace) ? key.substr(kNamespace.size()) : key;
}

bool matchesTarget(::Block const& block, std::string const& name, StatePairs const& states, bool requireComplete) {
    auto const& nbt = *block.mSerializationId;
    if (!nbt.contains("name", Tag::Type::String)
        || static_cast<std::string const&>(nbt.at("name").get<StringTag>()) != name) return false;
    if (states.empty() && !requireComplete) return true;
    if (!nbt.contains("states", Tag::Type::Compound)) return false;
    auto const& actual = nbt.at("states").get<CompoundTag>();
    if (requireComplete && actual.size() != states.size()) return false;
    return std::ranges::all_of(states, [&](auto const& pair) { return stateMatches(actual, pair.first, pair.second); });
}

::Block const* lookupPermutation(std::string const& name, StatePairs const& states, bool requireComplete) {
    // 与 Probe 一样遍历注册表实际排列，不用可能静默补默认态的 NBT 查询。
    auto const prototype = ::Block::tryGetFromRegistry(::HashedString{name});
    if (!prototype) return nullptr;
    for (auto state = states.begin(); state != states.end(); ++state) {
        auto const key = canonicalStateKey(state->first);
        if (std::any_of(states.begin(), state, [key](auto const& previous) {
                return canonicalStateKey(previous.first) == key;
            })) return nullptr;
    }
    if (matchesTarget(*prototype, name, states, requireComplete)) return &*prototype;

    ::Block const* result = nullptr;
    auto visit = [&](::Block const& candidate) {
        if (!matchesTarget(candidate, name, states, requireComplete)) return true;
        result = &candidate;
        return false;
    };
    prototype->getBlockType().forEachBlockPermutation(visit);
    return result;
}

} // namespace

std::string withNamespace(std::string_view name) {
    return name.find(':') == std::string_view::npos ? std::string{kNamespace} + std::string{name} : std::string{name};
}

::Block const* lookupJavaTarget(std::string const& name, StatePairs const& states, bool requireStateless) {
    // Java 转换可以只约束部分属性；只接受真实存在且满足全部要求的排列。
    return lookupPermutation(name, states, requireStateless && states.empty());
}

::Block const* lookupBedrockTarget(std::string const& name, StatePairs const& states) {
    return lookupPermutation(name, states, true);
}

std::string javaTargetText(::Block const& block, std::string const& name, StatePairs const& requested) {
    auto const& nbt = *block.mSerializationId;
    if (!nbt.contains("states", Tag::Type::Compound)) return buildStateText(name, requested);
    StatePairs states;
    for (auto const& [key, value] : nbt.at("states").get<CompoundTag>()) {
        if (value.hold<ByteTag>()) {
            states.emplace_back(key, std::to_string(static_cast<int>(value.get<ByteTag>())));
        } else if (value.hold<IntTag>()) {
            states.emplace_back(key, std::to_string(static_cast<int>(value.get<IntTag>())));
        } else if (value.hold<StringTag>()) {
            states.emplace_back(key, static_cast<std::string const&>(value.get<StringTag>()));
        } else {
            return buildStateText(name, requested);
        }
    }
    return buildStateText(name, states);
}

} // namespace litematicabe::mapping::detail

namespace litematicabe::mapping {

bool matchesAssistPlacement(::Block const& current, ::Block const& target) {
    if (current == target) return true;
    auto const& currentName = current.getTypeName();
    if (redstonePlacementName(currentName) != target.getTypeName()) return false;

    auto const& nbt = *current.mSerializationId;
    if (currentName == target.getTypeName()) {
        if (!nbt.contains("states", Tag::Type::Compound)) return false;
        auto const& states = nbt.at("states").get<CompoundTag>();
        if (!std::ranges::any_of(states, [&](auto const& state) {
                return isRedstoneActivationState(currentName, state.first);
            })) return false;
    }

    auto const text = detail::javaTargetText(current, currentName, {});
    auto const inactive = inactiveRedstonePlacement({currentName, parseStatePairs(stateBodyOf(text))});
    return inactive && detail::lookupBedrockTarget(inactive->name, inactive->states) == &target;
}

} // namespace litematicabe::mapping
