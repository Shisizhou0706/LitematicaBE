#include "LitematicaBE/mapping/JavaBlockMap.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace litematicabe::mapping {
namespace {

using Json = nlohmann::ordered_json;
using Kind = JavaBlockMap::Kind;

std::string qualified(std::string_view name) {
    return name.find(':') == std::string_view::npos ? "minecraft:" + std::string(name) : std::string(name);
}

std::string_view bare(std::string_view name) {
    if (name.starts_with("minecraft:")) name.remove_prefix(10);
    return name;
}

bool glob(std::string_view pattern, std::string_view name) {
    auto const star = pattern.find('*');
    if (star == std::string_view::npos) return pattern == name;
    if (!name.starts_with(pattern.substr(0, star))) return false;
    name.remove_prefix(star);
    pattern.remove_prefix(star + 1);
    for (std::size_t offset = 0; offset <= name.size(); ++offset) {
        if (glob(pattern, name.substr(offset))) return true;
    }
    return false;
}

std::string scalar(Json const& value) {
    if (value.is_string()) return value.get<std::string>();
    if (value.is_boolean() || value.is_number_integer()) return value.dump();
    throw std::runtime_error("expected a string, integer or boolean block state");
}

Json read(std::filesystem::path const& file) {
    std::ifstream input(file);
    if (!input) throw std::runtime_error("cannot read " + file.filename().string());
    return Json::parse(input);
}

struct StateRule {
    std::string target;
    std::string type;
    std::unordered_map<std::string, std::string> values;
    bool drop{};
};

using Rules = std::unordered_map<std::string, StateRule>;

void addRules(Rules& rules, Json const& data) {
    for (auto const& [key, value] : data.items()) {
        StateRule rule{value.value("to", key), value.value("type", ""), {}, value.value("drop", false)};
        auto const entries = value.value("map", Json::object());
        for (auto const& [from, to] : entries.items()) {
            rule.values.emplace(from, scalar(to));
        }
        rules.insert_or_assign(key, std::move(rule));
    }
}

std::optional<std::string> convertValue(StateRule const& rule, std::string const& input) {
    std::string value = input;
    if (!rule.values.empty()) {
        auto const match = rule.values.find(input);
        if (match == rule.values.end()) return std::nullopt;
        value = match->second;
    }
    if (rule.type == "bool") {
        if (value == "true" || value == "1") return "1";
        if (value == "false" || value == "0") return "0";
        return std::nullopt;
    }
    if (rule.type == "int") {
        int number{};
        auto const [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
        if (error != std::errc{} || end != value.data() + value.size()) return std::nullopt;
        return std::to_string(number);
    }
    return value;
}

struct Variant {
    std::string key;
    std::string value;
    std::string name;
    StatePairs states;
    bool clear{};
};

struct ExtraLayerRule {
    std::string value;
    BedrockBlockState block;
};

StatePairs constants(Json const& data) {
    StatePairs out;
    for (auto const& [key, value] : data.items()) out.emplace_back(key, scalar(value));
    return out;
}

void putState(StatePairs& states, std::string const& key, std::string value) {
    auto const found = std::ranges::find(states, key, &StatePair::first);
    if (found == states.end()) states.emplace_back(key, std::move(value));
    else found->second = std::move(value);
}

struct Plan {
    std::string target;
    Rules rules;
    StatePairs constants;
    std::vector<Variant> variants;
    std::string packedKey;
    std::vector<std::string> packedFrom;
    std::vector<std::string> combinedFrom;
    StateRule combined;
    bool legacyPassthrough{};
};

void loadLegacy(Plan& plan, Json const& rule) {
    plan.legacyPassthrough = true;
    for (auto const& key : rule.value("drop", Json::array())) {
        plan.rules[key.get<std::string>()].drop = true;
    }
    auto const renames = rule.value("rename", Json::object());
    for (auto const& [key, entry] : renames.items()) {
        StateRule converted{entry.at(0).get<std::string>(), {}, {}, false};
        for (auto const& [from, to] : entry.at(1).items()) converted.values.emplace(from, scalar(to));
        plan.rules.insert_or_assign(key, std::move(converted));
    }
    plan.constants = constants(rule.value("add", Json::object()));
    for (auto const& condition : rule.value("when", Json::array())) {
        plan.variants.push_back({
            condition.at("key").get<std::string>(), scalar(condition.at("is")), {},
            constants(condition.at("set")), false,
        });
    }
}

void loadFamily(Plan& plan, std::string const& name, Json const& family, Json const& overrides) {
    addRules(plan.rules, family.at("java"));
    plan.constants = constants(family.value("add", Json::object()));
    if (!family.contains("doubleName")) return;
    auto const& doubled = family.at("doubleName");
    constexpr std::string_view copperSuffix = "cut_copper_slab";
    bool const copper = plan.target.ends_with(copperSuffix);
    auto target = plan.target;
    if (overrides.contains(name)) target = overrides.at(name).at("name").get<std::string>();
    else if (copper) target.insert(target.size() - copperSuffix.size(), "double_");
    else if (target.ends_with("_slab")) target.replace(target.size() - 5, 5, "_double_slab");
    plan.variants.push_back({
        doubled.at("from").get<std::string>(), scalar(doubled.at("is")), target,
        {{"minecraft:vertical_half", "bottom"}}, true,
    });
}

void loadProjectRules(Plan& plan, Json const& data) {
    plan.target = data.value("name", plan.target);
    addRules(plan.rules, data.value("states", Json::object()));
    if (data.contains("combine")) {
        auto const& spec = data.at("combine");
        plan.combinedFrom = spec.at("from").get<std::vector<std::string>>();
        if (plan.combinedFrom.empty() || !spec.at("map").is_object() || spec.at("map").empty()) {
            throw std::runtime_error("combined block-state rule needs source properties and a value table");
        }
        Rules rule;
        addRules(rule, Json{{"combined", spec}});
        plan.combined = std::move(rule.at("combined"));
    }
    auto const fixedStates = constants(data.value("set", Json::object()));
    for (auto const& [key, value] : fixedStates) putState(plan.constants, key, value);
    for (auto const& item : data.value("variants", Json::array())) {
        plan.variants.push_back({
            item.at("key").get<std::string>(), scalar(item.at("is")),
            item.at("name").get<std::string>(), {}, false,
        });
    }
    if (data.contains("bitSet")) {
        auto const& spec = data.at("bitSet");
        plan.packedKey = spec.at("to").get<std::string>();
        plan.packedFrom = spec.at("from").get<std::vector<std::string>>();
        if (plan.packedFrom.empty() || plan.packedFrom.size() > 31) {
            throw std::runtime_error("invalid block-state bit set");
        }
    }
}

} // namespace

struct JavaBlockMap::Index {
    Rules global;
    std::unordered_map<std::string, Plan> blocks;
    std::unordered_set<std::string> filtered;
    std::unordered_set<std::string> dropped;
    std::unordered_map<std::string, ExtraLayerRule> extraLayers;
};

JavaBlockMap::JavaBlockMap() = default;
JavaBlockMap::~JavaBlockMap() = default;

JavaBlockMap& JavaBlockMap::getInstance() {
    static JavaBlockMap instance;
    return instance;
}

bool JavaBlockMap::load(std::filesystem::path const& directory) {
    try {
        auto const names = read(directory / "blockmap.json");
        auto const states = read(directory / "state_families.json");
        auto const project = read(directory / "project_rules.json");
        if (names.at("version") != 1 || states.at("version") != 1 || project.at("schema") != 1) {
            throw std::runtime_error("unsupported Java block mapping schema");
        }
        auto next = std::make_unique<Index>();
        addRules(next->global, states.at("global"));
        for (auto const& item : project.at("extraLayers")) {
            auto key = item.at("key").get<std::string>();
            ExtraLayerRule rule{scalar(item.at("is")), {
                item.at("name").get<std::string>(), constants(item.at("states")),
            }};
            if (!next->extraLayers.emplace(std::move(key), std::move(rule)).second) {
                throw std::runtime_error("duplicate extra layer property");
            }
        }
        for (auto const& name : names.at("filter")) next->filtered.insert(name.get<std::string>());
        for (auto const& name : names.at("connectors")) next->filtered.insert(name.get<std::string>());
        for (auto const& name : names.at("drop")) next->dropped.insert(name.get<std::string>());
        auto const& families = states.at("families");
        auto const& explicitStates = names.at("states");
        auto const& overrides = states.at("nameOverrides");
        auto const& projectBlocks = project.at("blocks");
        auto const projectFamilies = project.value("families", Json::array());
        auto const loadOverrides = [&](Plan& plan, std::string const& name) {
            for (auto const& spec : projectFamilies) {
                if (glob(spec.at("match").get_ref<std::string const&>(), bare(name))) loadProjectRules(plan, spec);
            }
            if (projectBlocks.contains(name)) loadProjectRules(plan, projectBlocks.at(name));
        };
        for (auto const& [name, entry] : names.at("nameMap").items()) {
            Plan plan;
            plan.target = (entry.is_array() ? entry.at(0) : entry).get<std::string>();
            auto const exact = std::find_if(families.begin(), families.end(), [&](Json const& spec) {
                return std::ranges::any_of(spec.at("match"), [&](Json const& pattern) {
                    return pattern.get_ref<std::string const&>() == bare(name);
                });
            });
            auto const family = exact != families.end() ? exact : std::find_if(families.begin(), families.end(), [&](Json const& spec) {
                return std::ranges::any_of(spec.at("match"), [&](Json const& pattern) {
                    return glob(pattern.get_ref<std::string const&>(), bare(name));
                });
            });
            if (family != families.end()) loadFamily(plan, name, *family, overrides);
            else if (explicitStates.contains(plan.target)) loadLegacy(plan, explicitStates.at(plan.target));
            loadOverrides(plan, name);
            next->blocks.emplace(name, std::move(plan));
        }
        for (auto item = projectBlocks.begin(); item != projectBlocks.end(); ++item) {
            auto const& name = item.key();
            if (next->blocks.contains(name)) continue;
            Plan plan;
            plan.target = name;
            loadOverrides(plan, name);
            next->blocks.emplace(name, std::move(plan));
        }
        auto const aliases = project.value("aliases", Json::object());
        for (auto const& [name, target] : aliases.items()) {
            auto const plan = next->blocks.at(target.get<std::string>());
            next->blocks.try_emplace(name, plan);
        }
        mIndex = std::move(next);
        mError.clear();
        return true;
    } catch (std::exception const& error) {
        mError = error.what();
        return false;
    }
}

JavaBlockMap::Result JavaBlockMap::map(std::string_view name, StatePairs const& properties) const {
    if (!mIndex) return {};
    auto const id = qualified(name);
    if (mIndex->filtered.contains(id)) return {Kind::Filtered};
    if (mIndex->dropped.contains(id)) return {Kind::Dropped};
    auto const block = mIndex->blocks.find(id);
    if (block == mIndex->blocks.end()) return {Kind::Unmapped};

    auto const& plan = block->second;
    Result out{Kind::Mapped, {plan.target, {}}};
    auto& states = out.primary.states;
    states.reserve(properties.size());
    unsigned packed{};
    bool hasPacked = false;
    bool clear = false;
    for (auto const& [key, value] : properties) {
        auto const extra = mIndex->extraLayers.find(key);
        if (extra != mIndex->extraLayers.end()) {
            if (value == extra->second.value) out.extra = extra->second.block;
            continue;
        }
        for (auto const& variant : plan.variants) {
            if (variant.key != key || variant.value != value) continue;
            if (!variant.name.empty()) out.primary.name = variant.name;
            if (variant.clear) {
                states.clear();
                clear = true;
            }
            for (auto const& [dest, v] : variant.states) putState(states, dest, v);
        }
        if (clear) continue;
        if (std::ranges::find(plan.combinedFrom, key) != plan.combinedFrom.end()) continue;
        auto const bit = std::find(plan.packedFrom.begin(), plan.packedFrom.end(), key);
        if (bit != plan.packedFrom.end() && (value == "true" || value == "false")) {
            hasPacked = true;
            if (value == "true") packed |= 1U << (bit - plan.packedFrom.begin());
            continue;
        }
        auto const local = plan.rules.find(key);
        auto const global = mIndex->global.find(key);
        StateRule const* rule = local == plan.rules.end() ? nullptr : &local->second;
        if (!rule && plan.legacyPassthrough) {
            putState(states, key, value);
            continue;
        }
        if (!rule && global != mIndex->global.end()) rule = &global->second;
        if (rule && rule->drop) continue;
        if (rule) {
            if (auto converted = convertValue(*rule, value)) {
                putState(states, rule->target, std::move(*converted));
                continue;
            }
        }
        out.unsupportedKeys.push_back(key);
    }
    if (!clear) {
        if (!plan.combinedFrom.empty()) {
            std::string input;
            for (auto const& key : plan.combinedFrom) {
                if (!input.empty()) input += '/';
                auto const property = std::ranges::find(properties, key, &StatePair::first);
                if (property != properties.end()) input += property->second;
            }
            if (auto value = convertValue(plan.combined, input)) {
                putState(states, plan.combined.target, std::move(*value));
            } else if (!input.empty()) {
                for (auto const& key : plan.combinedFrom) out.unsupportedKeys.push_back(key);
            }
        }
        if (hasPacked) putState(states, plan.packedKey, std::to_string(packed));
        for (auto const& [key, value] : plan.constants) putState(states, key, value);
    }
    std::ranges::sort(states, {}, &StatePair::first);
    return out;
}

} // namespace litematicabe::mapping
