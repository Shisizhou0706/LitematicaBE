#include "LitematicaBE/mapping/GhostMap.h"

#include "LitematicaBE/core/util/TextEncoding.h"

#include "ll/api/mod/Mod.h"
#include "ll/api/mod/NativeMod.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <map>
#include <set>
#include <fstream>
#include <memory>
#include <system_error>

namespace litematicabe::mapping {

namespace {

using json = nlohmann::ordered_json;
using States = std::map<std::string, std::string>;

json const& field(json const& node, std::string const& key) {
    static json const empty;
    auto const it = node.find(key);
    return it == node.end() ? empty : *it;
}

std::string text(json const& value) {
    if (value.is_string()) return value.get<std::string>();
    return value.is_primitive() && !value.is_null() ? value.dump() : std::string{};
}

std::string lower(std::string_view value) {
    std::string out{value};
    for (auto& c : out) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return out;
}

std::string bare(std::string_view value) {
    auto const colon = value.find(':');
    return lower(colon == value.npos ? value : value.substr(colon + 1));
}

std::string boolean(std::string const& value) {
    auto const normalized = lower(value);
    if (normalized == "true") return "1";
    if (normalized == "false") return "0";
    return normalized;
}

bool flag(json const& rule, std::string const& key) { return field(rule, key) == true; }

bool matches(std::string_view pattern, std::string_view value) {
    if (pattern == "*") return true;
    if (pattern.starts_with('*') && pattern.ends_with('*'))
        return value.find(pattern.substr(1, pattern.size() - 2)) != value.npos;
    if (pattern.starts_with('*')) return value.ends_with(pattern.substr(1));
    if (pattern.ends_with('*')) return value.starts_with(pattern.substr(0, pattern.size() - 1));
    return pattern == value;
}

bool conditions(json const& when, States const& source) {
    for (auto const& [key, expected] : when.items()) {
        auto const it = source.find(bare(key));
        auto const want = text(expected);
        if (it == source.end() || (want != "*" && boolean(it->second) != boolean(want)
                                  && it->second != want)) return false;
    }
    return true;
}

void replaceAll(std::string& value, std::string_view from, std::string_view to) {
    if (from.empty()) return;
    for (std::size_t pos = 0; (pos = value.find(from, pos)) != value.npos; pos += to.size())
        value.replace(pos, from.size(), to);
}

std::string materialOf(std::string name, json const& spec) {
    for (auto const& strip : field(spec, "strip")) {
        auto const suffix = text(strip);
        if (!suffix.empty() && name.ends_with(suffix)) {
            name.resize(name.size() - suffix.size());
            break;
        }
    }
    auto const& exact = field(field(spec, "aliasExact"), name);
    if (exact.is_string()) name = text(exact);
    for (auto const& [from, to] : field(spec, "alias").items()) replaceAll(name, from, text(to));
    return name;
}

States mapStates(json const& rule, json const& only, json const& globals, States const& source) {
    States out;
    std::set<std::string> consumed;
    for (auto const& [key, spec] : field(rule, "ghostStates").items()) {
        if (!only.empty() && std::find(only.begin(), only.end(), key) == only.end()) continue;
        if (spec.contains("value")) {
            out[key] = lower(text(spec["value"]));
            continue;
        }
        auto const from = bare(text(field(spec, "from")));
        auto const it = source.find(from);
        if (it == source.end()) continue;
        bool const isBool = field(spec, "type") == "bool";
        auto value = isBool ? boolean(it->second) : it->second;
        if (isBool && value != "0" && value != "1") continue;
        auto const& mapping = field(spec, "map");
        if (mapping.is_object()) {
            bool found = false;
            for (auto const& [input, output] : mapping.items()) {
                if ((isBool ? boolean(input) : input) == value) {
                    out[key] = text(output);
                    found = true;
                }
            }
            if (!found) continue;
        } else {
            out[key] = std::move(value);
        }
        consumed.insert(from);
    }
    for (auto const& key : field(rule, "drop")) consumed.insert(bare(text(key)));
    for (auto const& [key, spec] : globals.items()) {
        auto const from = bare(key);
        auto const it = source.find(from);
        if (it == source.end() || !consumed.insert(from).second || flag(spec, "drop")) continue;
        auto target = text(field(spec, "to"));
        if (target.empty()) target = from;
        auto value = field(spec, "type") == "bool" ? boolean(it->second) : it->second;
        auto const& mapped = field(field(spec, "map"), value);
        out.try_emplace(bare(target), mapped.is_null() ? value : text(mapped));
    }
    return out;
}

bool validState(json const& spec, std::string& value) {
    if (spec.is_null()) return false;
    if (field(spec, "kind") == "enum") {
        if (flag(spec, "boolean")) {
            auto const normalized = boolean(value);
            if (normalized == "0" || normalized == "1") value = normalized == "1" ? "true" : "false";
        }
        auto const& values = field(spec, "values");
        return std::find(values.begin(), values.end(), value) != values.end();
    }
    if (field(spec, "kind") == "range") {
        int number{};
        auto const [end, ec] = std::from_chars(value.data(), value.data() + value.size(), number);
        return ec == std::errc{} && end == value.data() + value.size()
            && field(spec, "min") <= number && field(spec, "max") >= number;
    }
    return true;
}

using FamilyPatterns = std::vector<std::pair<std::string, std::string>>;

GhostResolveResult resolveV2(
    json const& root, FamilyPatterns const& patterns, std::string const& fallback,
    std::string const& name, States const& source
) {
    auto const& registry = root["ghostAttrs"];
    auto finish = [&](std::string ghost, States states) -> GhostResolveResult {
        auto const it = registry.find(ghost);
        if (it == registry.end()) return {fallback, {}, false};
        GhostResolveResult result{std::move(ghost), {}, true};
        auto const& domains = field(*it, "stateDomains");
        for (auto& [key, value] : states) {
            if (validState(field(domains, key), value)) result.extraStates.emplace_back(key, std::move(value));
        }
        return result;
    };
    auto const& globals = root["global"];
    for (auto const& rule : root["nameOverrides"]) {
        auto const& match = field(rule, "match");
        if (std::none_of(match.begin(), match.end(), [&](auto const& p) { return matches(text(p), name); })
            || !conditions(field(rule, "when"), source)) continue;
        auto ghost = text(field(rule, "ghost"));
        replaceAll(ghost, "{material}", materialOf(name, field(rule, "material")));
        return finish(std::move(ghost), flag(rule, "clearStates") ? States{} : mapStates(rule, {}, globals, source));
    }
    auto const& blocks = root["blocks"];
    auto entry = blocks.find("minecraft:" + name);
    if (entry == blocks.end()) entry = blocks.find(name);
    if (entry != blocks.end()) {
        std::string ghost;
        for (auto const& variant : field(*entry, "when")) {
            if (!conditions(field(variant, "if"), source)) continue;
            ghost = text(field(variant, "ghost"));
            break;
        }
        if (ghost.empty()) ghost = text(field(*entry, "ghost"));
        if (!ghost.empty()) return finish(std::move(ghost), mapStates(*entry, {}, globals, source));
    }
    auto const family = std::find_if(patterns.begin(), patterns.end(),
                                     [&](auto const& item) { return matches(item.first, name); });
    if (family != patterns.end()) {
        auto const& rule = root["families"][family->second];
        auto const material = materialOf(name, field(rule, "material"));
        for (auto const& variant : field(rule, "variants")) {
            auto const required = field(variant, "whenMaterial");
            if ((required == "any" && material.empty()) || (required == "none" && !material.empty())
                || !conditions(field(variant, "when"), source)) continue;
            auto ghost = text(field(variant, "ghost"));
            if (material.empty()) {
                auto explicitGhost = text(field(variant, "ghostNoMaterial"));
                if (!explicitGhost.empty()) ghost = std::move(explicitGhost);
                else replaceAll(ghost, "_{material}", "");
            } else {
                replaceAll(ghost, "{material}", material);
            }
            return finish(std::move(ghost), mapStates(rule, field(variant, "onlyStates"), globals, source));
        }
    }
    auto const& direct = root["direct"];
    auto const& excluded = field(direct, "exclude");
    if (std::none_of(excluded.begin(), excluded.end(), [&](auto const& item) { return bare(text(item)) == name; })) {
        auto const& suffixes = field(direct, "aliasSuffixes");
        auto const defaultSuffix = json::array({""});
        for (auto const& suffix : suffixes.empty() ? defaultSuffix : suffixes) {
            auto ghost = direct.value("template", "lit:g_{bare}");
            replaceAll(ghost, "{bare}", name + text(suffix));
            if (registry.contains(ghost)) return finish(std::move(ghost), mapStates({}, {}, globals, source));
        }
    }
    return {fallback, {}, false};
}

} // namespace

struct GhostMap::Impl {
    json root;
    FamilyPatterns patterns;
};

GhostMap& GhostMap::getInstance() {
    static GhostMap instance;
    return instance;
}

bool GhostMap::load(std::filesystem::path const& file) {
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) {
        mLastError = "找不到映射表：" + ::litematicabe::util::toUtf8(file);
        return false;
    }

    std::ifstream in(file, std::ios::binary);
    if (!in) {
        mLastError = "无法打开映射表：" + ::litematicabe::util::toUtf8(file);
        return false;
    }

    auto impl = std::make_unique<Impl>();
    try {
        in >> impl->root;
        auto const& root = impl->root;
        if (field(root, "schema") != 2 || field(root, "target") != "mcstructure") {
            mLastError = "映射表不是 mcstructure V2";
            return false;
        }
        for (auto const* key : {"blocks", "families", "direct", "global", "ghostAttrs"}) {
            if (!field(root, key).is_object()) {
                mLastError = std::string{"V2 映射表缺少对象字段："} + key;
                return false;
            }
        }
        auto const fallback = text(field(root, "default"));
        auto const& attrs = root["ghostAttrs"];
        if (!root["nameOverrides"].is_array() || fallback.empty() || !attrs.contains(fallback)
            || std::any_of(attrs.begin(), attrs.end(), [](auto const& meta) {
                   return !field(meta, "stateDomains").is_object();
               })) {
            mLastError = "V2 映射表缺少换名规则、默认虚影或虚影状态域";
            return false;
        }
        for (auto const& [name, family] : root["families"].items())
            for (auto const& pattern : field(family, "match"))
                impl->patterns.emplace_back(text(pattern), name);
        std::stable_sort(impl->patterns.begin(), impl->patterns.end(), [](auto const& a, auto const& b) {
            return a.first.size() != b.first.size() ? a.first.size() > b.first.size() : a.second < b.second;
        });
        mDefaultGhost = fallback;
    } catch (std::exception const& e) {
        mLastError = std::string{"V2 映射表 JSON 解析失败："} + e.what();
        return false;
    }
    mImpl         = std::move(impl);
    mLoaded       = true;
    mStats.blocks = mImpl->root["blocks"].size();
    mCache.clear();
    mLastError.clear();
    return true;
}

bool GhostMap::ensureLoaded() {
    if (mLoaded) {
        return true;
    }

    std::vector<std::filesystem::path> candidates;
    if (auto nativeMod = ::ll::mod::NativeMod::current()) {
        auto const dir = nativeMod->getModDir();
        candidates.push_back(dir / "data" / "ghost_map_v2.json");
        candidates.push_back(dir / "ghost_map_v2.json");
    }

    for (auto const& path : candidates) {
        if (load(path)) {
            return true;
        }
    }
    if (mLastError.empty()) {
        mLastError = "未找到 ghost_map_v2.json";
    }
    return false;
}

bool GhostMap::loadFromModDir() {
    mLoaded = false;
    if (ensureLoaded()) return true;
    mLoaded = static_cast<bool>(mImpl);
    return false;
}

GhostResolveResult GhostMap::resolve(
    std::string_view                                       javaName,
    std::vector<std::pair<std::string, std::string>> const& states
) {
    if (!mLoaded && !ensureLoaded()) {
        GhostResolveResult fallback;
        fallback.ghost = mDefaultGhost.empty() ? "lit:g_generic" : mDefaultGhost;
        ++mStats.misses;
        return fallback;
    }

    States source;
    for (auto const& [key, value] : states) source[bare(key)] = value;
    auto const name = bare(javaName);
    auto key = json::array({name, source}).dump();
    if (auto const it = mCache.find(key); it != mCache.end()) {
        ++mStats.hits;
        return it->second;
    }
    ++mStats.misses;

    auto result = resolveV2(mImpl->root, mImpl->patterns, mDefaultGhost, name, source);
    mCache.emplace(std::move(key), result);
    return result;
}

std::string GhostMap::resolveStateString(
    std::string_view javaName,
    std::vector<std::pair<std::string, std::string>> const& states
) {
    auto result = resolve(javaName, states);
    if (result.extraStates.empty()) return result.ghost;
    result.ghost += '[';
    for (auto const& [key, value] : result.extraStates) {
        if (result.ghost.back() != '[') result.ghost += ',';
        result.ghost += key + '=' + value;
    }
    result.ghost += ']';
    return result.ghost;
}

void GhostMap::clearCache() {
    mCache.clear();
}

GhostMap::Stats GhostMap::stats() const {
    auto s       = mStats;
    s.cacheSize  = mCache.size();
    return s;
}

} // namespace litematicabe::mapping
