#include "PackInstall.h"

#include "PackArchive.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace litematicabe::core::pack {
namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;
using detail::asciiLower;
using detail::manifestName;
using Version = std::array<std::uint32_t, 3>;
constexpr auto maxJsonBytes = 4u * 1024 * 1024;

struct Manifest {
    std::string uuid;
    Version version;
};

struct Plan {
    fs::path packTarget;
    fs::path registrationTarget;
    std::optional<std::string> registration;
    Manifest active;
};

std::string pathText(fs::path const& path) {
    auto const value = path.u8string();
    return {value.begin(), value.end()};
}

[[noreturn]] void fail(char const* reason, fs::path const& path) {
    throw std::runtime_error(std::string(reason) + ": " + pathText(path));
}

fs::file_status checkedStatus(fs::path const& path) {
    auto const stat = fs::symlink_status(path);
    if (fs::is_symlink(stat)) fail("拒绝使用符号链接", path);
#ifdef _WIN32
    if (fs::exists(stat)) {
        auto const attr = GetFileAttributesW(path.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) fail("无法检查路径属性", path);
        if (attr & FILE_ATTRIBUTE_REPARSE_POINT) fail("拒绝使用 Windows 重解析点", path);
    }
#endif
    return stat;
}

bool checkDirectory(fs::path const& path) {
    auto const stat = checkedStatus(path);
    if (!fs::exists(stat)) return false;
    if (!fs::is_directory(stat)) fail("预期为目录", path);
    return true;
}

std::optional<std::string> readText(fs::path const& path) {
    auto const stat = checkedStatus(path);
    if (!fs::exists(stat)) return std::nullopt;
    if (!fs::is_regular_file(stat)) fail("预期为普通文件", path);
    auto const size = fs::file_size(path);
    if (size > maxJsonBytes) fail("文件超过大小限制", path);
    std::string text(static_cast<std::size_t>(size), '\0');
    std::ifstream stream(path, std::ios::binary);
    if (!stream || !stream.read(text.data(), static_cast<std::streamsize>(text.size()))) fail("无法读取文件", path);
    return text;
}

std::string_view trim(std::string_view value) {
    auto const first = value.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    return value.substr(first, value.find_last_not_of(" \t\r") - first + 1);
}

fs::path worldPath(fs::path const& root) {
    std::string name = "Bedrock level";
    if (auto const properties = readText(root / "server.properties")) {
        std::string_view remaining(*properties);
        constexpr std::string_view bom = "\xEF\xBB\xBF";
        if (remaining.starts_with(bom)) remaining.remove_prefix(bom.size());
        while (!remaining.empty()) {
            auto const end = remaining.find('\n');
            auto const line = trim(remaining.substr(0, end));
            auto const equals = line.find('=');
            if (equals != std::string_view::npos && trim(line.substr(0, equals)) == "level-name") {
                name = trim(line.substr(equals + 1));
            }
            if (end == std::string_view::npos) break;
            remaining.remove_prefix(end + 1);
        }
    }
    if (!detail::safeComponent(name)) throw std::runtime_error("server.properties 的 level-name 不安全");
    auto const worlds = root / "worlds";
    checkDirectory(worlds);
    auto const world = worlds / fs::path(std::u8string(name.begin(), name.end()));
    checkDirectory(world);
    return world;
}

bool validUuid(std::string_view uuid) {
    if (uuid.size() != std::string_view("00000000-0000-0000-0000-000000000000").size()) return false;
    constexpr std::array separators{8u, 13u, 18u, 23u};
    for (std::size_t i = 0; i < uuid.size(); ++i) {
        if (std::ranges::find(separators, i) != separators.end()) {
            if (uuid[i] != '-') return false;
        } else if (std::string_view("0123456789abcdef").find(uuid[i]) == std::string_view::npos) {
            return false;
        }
    }
    return true;
}

std::optional<std::string> manifestUuid(Json const& doc) {
    if (!doc.is_object() || !doc.contains("header")) return std::nullopt;
    auto const& header = doc.at("header");
    if (!header.is_object() || !header.contains("uuid") || !header.at("uuid").is_string()) return std::nullopt;
    auto uuid = asciiLower(header.at("uuid").get_ref<std::string const&>());
    if (!validUuid(uuid)) return std::nullopt;
    return uuid;
}

std::optional<Version> manifestVersion(Json const& doc) {
    auto const& header = doc.at("header");
    if (!header.contains("version")) return std::nullopt;
    auto const& value = header.at("version");
    Version version{};
    if (!value.is_array() || value.size() != version.size()) return std::nullopt;
    for (std::size_t i = 0; i < version.size(); ++i) {
        auto const& part = value[i];
        if (!part.is_number_integer() || (!part.is_number_unsigned() && part.get<std::int64_t>() < 0)) {
            return std::nullopt;
        }
        auto const number = part.get<std::uint64_t>();
        if (number > (std::numeric_limits<std::uint32_t>::max)()) return std::nullopt;
        version[i] = static_cast<std::uint32_t>(number);
    }
    return version;
}

Manifest embeddedManifest(detail::Payload const& payload) {
    auto const entry = payload.find(manifestName);
    if (entry == payload.end() || entry->second.size() > maxJsonBytes) {
        throw std::runtime_error("内嵌投影包 manifest.json 缺失或过大");
    }
    auto const doc = Json::parse(entry->second, nullptr, false);
    auto const uuid = manifestUuid(doc);
    auto const version = uuid ? manifestVersion(doc) : std::nullopt;
    if (!version) throw std::runtime_error("内嵌投影包 manifest.json 的 UUID 或版本无效");
    return {*uuid, *version};
}

std::optional<Version> installedVersion(fs::path const& directory, std::string const& uuid, bool canonical) {
    auto const manifest = directory / manifestName;
    auto const text = readText(manifest);
    auto const doc = text ? Json::parse(*text, nullptr, false) : Json{};
    if (manifestUuid(doc) != uuid) {
        if (canonical) fail("同名目录的投影包 manifest.json 缺失、无效或 UUID 不匹配", manifest);
        return std::nullopt;
    }
    auto const version = manifestVersion(doc);
    if (!version) fail("匹配 UUID 的投影包版本无效", manifest);
    return version;
}

struct Installed {
    fs::path canonical;
    std::optional<Version> best;
};

Installed scanInstalled(fs::path const& parent, detail::PackSpec const& spec, Manifest const& embedded) {
    Installed result;
    if (!checkDirectory(parent)) return result;
    auto const canonicalName = asciiLower(spec.folder);
    for (auto const& entry : fs::directory_iterator(parent)) {
        auto const canonical = asciiLower(pathText(entry.path().filename())) == canonicalName;
        if (!canonical && (entry.is_symlink() || !entry.is_directory())) continue;
        if (!checkDirectory(entry.path())) continue;
        auto const version = installedVersion(entry.path(), embedded.uuid, canonical);
        if (canonical) {
            if (!result.canonical.empty()) fail("存在多个大小写冲突的同名目录", parent);
            result.canonical = entry.path();
        }
        if (version > result.best) result.best = version;
    }
    return result;
}

std::optional<std::string> buildRegistration(fs::path const& target, Manifest const& active) {
    auto const text = readText(target);
    auto const original = text ? Json::parse(*text, nullptr, false) : Json::array();
    if (!original.is_array()) fail("世界包登记文件必须是有效的 JSON 数组", target);
    auto updated = Json::array();
    bool registered = false;
    for (auto entry : original) {
        if (entry.is_object() && entry.contains("pack_id") && entry["pack_id"].is_string()
            && asciiLower(entry["pack_id"].get_ref<std::string const&>()) == active.uuid) {
            if (registered) continue;
            entry["pack_id"] = active.uuid;
            entry["version"] = active.version;
            registered = true;
        }
        updated.push_back(std::move(entry));
    }
    if (!registered) updated.push_back({{"pack_id", active.uuid}, {"version", active.version}});
    if (updated == original) return std::nullopt;
    return updated.dump(2) + '\n';
}

Plan planInstall(fs::path const& world, detail::PackSpec const& spec, Manifest const& embedded) {
    auto const parent = world / spec.category;
    // 全局旧副本不归当前世界所有：既不改动，也不以其版本跳过世界包安装。
    auto const local = scanInstalled(parent, spec, embedded);
    Plan plan;
    plan.active = embedded;
    if (local.best && *local.best >= embedded.version) {
        plan.active.version = *local.best;
    } else {
        plan.packTarget = local.canonical.empty() ? parent / spec.folder : local.canonical;
    }
    plan.registrationTarget = world / spec.registration;
    plan.registration = buildRegistration(plan.registrationTarget, plan.active);
    return plan;
}

void writeText(fs::path const& path, std::string const& text) {
    std::ofstream stream(path, std::ios::binary);
    if (!stream || !stream.write(text.data(), static_cast<std::streamsize>(text.size()))) fail("无法写入暂存文件", path);
    stream.close();
    if (!stream) fail("无法关闭暂存文件", path);
}

class Transaction {
    struct Change {
        fs::path target;
        fs::path staged;
        fs::path backup;
        bool backedUp = false;
        bool applied = false;
    };

    fs::path stage_;
    std::vector<Change> changes_;
    std::vector<fs::path> created_;
    bool keepStage_ = false;

    void ensureParent(fs::path const& path) {
        if (checkDirectory(path)) return;
        ensureParent(path.parent_path());
        created_.push_back(path);
        if (!fs::create_directory(path)) fail("无法创建安装目录", path);
    }

    bool rollback() {
        bool ok = true;
        std::error_code error;
        for (auto it = changes_.rbegin(); it != changes_.rend(); ++it) {
            if (it->applied) {
                fs::rename(it->target, it->staged, error);
                ok &= !error;
            }
            if (it->backedUp) {
                fs::rename(it->backup, it->target, error);
                ok &= !error;
            }
        }
        for (auto it = created_.rbegin(); it != created_.rend(); ++it) {
            fs::remove(*it, error);
            ok &= !error;
        }
        keepStage_ = !ok;
        return ok;
    }

public:
    explicit Transaction(fs::path const& root) {
        constexpr auto attempts = 100;
        for (int i = 0; i < attempts; ++i) {
            stage_ = root / (".litematicabe-packs-stage-" + std::to_string(i));
            if (fs::create_directory(stage_)) return;
        }
        fail("无法分配投影包暂存目录", root);
    }

    ~Transaction() {
        if (keepStage_) return;
        std::error_code ignored;
        fs::remove_all(stage_, ignored);
    }

    fs::path stage(fs::path const& target) {
        auto const index = std::to_string(changes_.size());
        auto const path = stage_ / (index + "-new");
        changes_.push_back({target, path, stage_ / (index + "-old")});
        return path;
    }

    void commit() {
        try {
            for (auto& change : changes_) {
                ensureParent(change.target.parent_path());
                if (fs::exists(checkedStatus(change.target))) {
                    fs::rename(change.target, change.backup);
                    change.backedUp = true;
                }
                fs::rename(change.staged, change.target);
                change.applied = true;
            }
        } catch (std::exception const&) {
            if (!rollback()) fail("安装失败且回滚不完整；请保留暂存目录", stage_);
            throw;
        }
    }
};

void apply(fs::path const& root, std::array<Plan, detail::specs.size()> const& plans, detail::Archive const& payloads) {
    if (std::ranges::none_of(plans, [](Plan const& plan) { return !plan.packTarget.empty() || plan.registration; })) return;
    Transaction tx(root);
    for (std::size_t i = 0; i < plans.size(); ++i) {
        auto const& plan = plans[i];
        if (plan.packTarget.empty()) continue;
        auto const slot = tx.stage(plan.packTarget);
        for (auto const& [path, contents] : payloads[i]) {
            auto const output = slot / path;
            fs::create_directories(output.parent_path());
            writeText(output, contents);
        }
    }
    for (auto const& plan : plans) {
        if (plan.registration) writeText(tx.stage(plan.registrationTarget), *plan.registration);
    }
    tx.commit();
}

} // namespace

bool installProjectionPacks(fs::path const& serverRoot, std::span<unsigned char const> archive, std::string& status) {
    try {
        auto const root = fs::absolute(serverRoot).lexically_normal();
        if (!checkDirectory(root)) fail("服务端根目录不存在", root);
        auto const world = worldPath(root);
        auto const payloads = detail::readArchive(archive);
        std::array<Manifest, detail::specs.size()> embedded;
        for (std::size_t i = 0; i < embedded.size(); ++i) embedded[i] = embeddedManifest(payloads[i]);
        if (embedded[0].uuid == embedded[1].uuid) throw std::runtime_error("内嵌 BP/RP 的 UUID 不能相同");
        std::array<Plan, detail::specs.size()> plans;
        for (std::size_t i = 0; i < plans.size(); ++i) plans[i] = planInstall(world, detail::specs[i], embedded[i]);
        auto result = std::string("投影包已登记：BP ") + Json(plans[0].active.version).dump()
                    + "，RP " + Json(plans[1].active.version).dump() + "；世界 " + pathText(world.filename());
        apply(root, plans, payloads);
        status = std::move(result);
        return true;
    } catch (std::exception const& error) {
        status = error.what();
        return false;
    }
}

} // namespace litematicabe::core::pack
