#include "LitematicaBE/core/pack/PackInstall.h"

#include <miniz/miniz.h>
#include <nlohmann/json.hpp>

#include <array>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;
using litematicabe::core::pack::installProjectionPacks;
using Version = std::array<int, 3>;
using Entry = std::pair<std::string, std::string>;
constexpr auto bpId = "70c71811-78e1-4b8f-803f-1f060db51f5d";
constexpr auto rpId = "eaaf9ec6-50e3-463d-b011-2325d0f083d6";
constexpr auto otherId = "11111111-2222-3333-4444-555555555555";
constexpr auto bpPath = "behavior_packs/LitematicaBE_BP";
constexpr auto rpPath = "resource_packs/LitematicaBE_RP";
constexpr auto bpRefs = "world_behavior_packs.json";
constexpr auto rpRefs = "world_resource_packs.json";
constexpr Version bundledBp{1, 1, 89};
constexpr Version bundledRp{2, 0, 4};

void require(bool condition, std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

struct Fixture {
    fs::path root;
    fs::path world;

    explicit Fixture(std::string_view worldName = "Bedrock level") {
        auto const temporary = fs::temp_directory_path();
        constexpr int attempts = 500;
        for (int i = 0; i < attempts; ++i) {
            auto const candidate = temporary / ("litematicabe-pack-install-test-" + std::to_string(i));
            if (!fs::create_directory(candidate)) continue;
            root = candidate;
            world = root / "worlds" / fs::path(std::u8string(worldName.begin(), worldName.end()));
            return;
        }
        throw std::runtime_error("无法建立隔离测试目录");
    }

    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    Fixture(Fixture const&) = delete;
    Fixture& operator=(Fixture const&) = delete;
};

void writeFile(fs::path const& path, std::string const& data) {
    fs::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream << data;
    stream.close();
    require(static_cast<bool>(stream), "无法写入测试文件");
}

std::string readFile(fs::path const& path) {
    std::ifstream stream(path, std::ios::binary);
    require(static_cast<bool>(stream), "无法读取测试文件: " + path.generic_string());
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

std::string manifest(char const* id, Json version) {
    return Json{{"header", {{"uuid", id}, {"version", std::move(version)}}}}.dump();
}

struct ZipWriter {
    mz_zip_archive zip{};
    ZipWriter() { require(mz_zip_writer_init_heap(&zip, 0, 0), "无法初始化 ZIP"); }
    ~ZipWriter() { mz_zip_writer_end(&zip); }
    ZipWriter(ZipWriter const&) = delete;
    ZipWriter& operator=(ZipWriter const&) = delete;
};

std::vector<unsigned char> makeZip(std::vector<Entry> const& entries) {
    ZipWriter out;
    for (auto const& [path, bytes] : entries) {
        require(mz_zip_writer_add_mem(&out.zip, path.c_str(), bytes.data(), bytes.size(), MZ_DEFAULT_COMPRESSION),
                "无法写入 ZIP 条目: " + path);
    }
    void* data = nullptr;
    std::size_t size = 0;
    auto const ok = mz_zip_writer_finalize_heap_archive(&out.zip, &data, &size);
    std::unique_ptr<void, decltype(&mz_free)> const owner(data, &mz_free);
    require(ok, "无法结束 ZIP 写入");
    auto const* bytes = static_cast<unsigned char const*>(data);
    return {bytes, bytes + size};
}

std::vector<Entry> validEntries() {
    return {
        {"behavior_packs/", ""},
        {std::string(bpPath) + "/manifest.json", manifest(bpId, bundledBp)},
        {std::string(bpPath) + "/blocks/", ""},
        {std::string(bpPath) + "/blocks/block.json", "BP payload"},
        {std::string(rpPath) + "/manifest.json", manifest(rpId, bundledRp)},
        {std::string(rpPath) + "/textures/ghost.png", std::string("\0\xFF", 2)},
        {std::string(rpPath) + "/textures/empty.txt", ""},
    };
}

void install(Fixture const& fixture, std::vector<unsigned char> const& archive) {
    std::string status;
    auto const installed = installProjectionPacks(fixture.root, archive, status);
    require(installed, status);
    require(!status.empty(), "未返回安装信息");
}

void reject(Fixture const& fixture, std::vector<unsigned char> const& archive) {
    std::string status;
    require(!installProjectionPacks(fixture.root, archive, status), "错误输入安装成功");
    require(!status.empty(), "未返回错误信息");
}

Json reference(char const* id, Version version) {
    return {{"pack_id", id}, {"version", version}};
}

void firstInstall(std::vector<unsigned char> const& archive) {
    Fixture fixture;
    install(fixture, archive);
    require(readFile(fixture.world / bpPath / "blocks/block.json") == "BP payload", "世界 BP 内容不正确");
    require(readFile(fixture.world / rpPath / "textures/ghost.png") == std::string("\0\xFF", 2), "世界 RP 二进制不正确");
    require(fs::file_size(fixture.world / rpPath / "textures/empty.txt") == 0, "未写入空文件");
    require(!fs::exists(fixture.root / "behavior_packs") && !fs::exists(fixture.root / "resource_packs"), "首装创建了全局包目录");
    auto const bp = fixture.world / bpRefs;
    auto const rp = fixture.world / rpRefs;
    require(Json::parse(readFile(bp)) == Json::array({reference(bpId, bundledBp)}), "BP 版本未登记");
    require(Json::parse(readFile(rp)) == Json::array({reference(rpId, bundledRp)}), "RP 版本未登记");
    auto const previous = readFile(bp);
    install(fixture, archive);
    require(readFile(bp) == previous, "重复安装改写了登记文件");
}

void preserveExisting(std::vector<unsigned char> const& archive) {
    Fixture fixture("专用 世界");
    writeFile(fixture.root / "server.properties", "\xEF\xBB\xBF# 注释\r\nlevel-name=专用 世界\r\n");
    auto const renamed = fixture.world / "behavior_packs/world-custom";
    auto const equal = fixture.world / "resource_packs/world-custom";
    auto const canonical = fixture.root / bpPath;
    constexpr Version newer{1, 2, 0};
    writeFile(renamed / "manifest.json", manifest("70C71811-78E1-4B8F-803F-1F060DB51F5D", newer));
    writeFile(equal / "manifest.json", manifest(rpId, bundledRp));
    writeFile(canonical / "manifest.json", manifest(bpId, Version{1, 1, 5}));
    writeFile(renamed / "custom.txt", "world");
    writeFile(equal / "custom.txt", "world RP");
    writeFile(canonical / "old.txt", "old");
    writeFile(fixture.world / "behavior_packs/unrelated/manifest.json", "{");
    auto unrelated = reference(otherId, Version{9, 0, 0});
    unrelated["settings"] = {1, 2};
    auto entry = reference(bpId, Version{0, 0, 1});
    entry["custom"] = true;
    auto const previous = Json::array({unrelated, entry, entry});
    writeFile(fixture.world / bpRefs, previous.dump());
    install(fixture, archive);
    require(readFile(renamed / "custom.txt") == "world", "覆盖了更高版本世界包");
    require(readFile(equal / "custom.txt") == "world RP", "覆盖了同版本世界包");
    require(readFile(canonical / "old.txt") == "old", "改动了未被选中的旧全局包");
    require(!fs::exists(fixture.world / bpPath) && !fs::exists(fixture.world / rpPath), "已有同版或更高世界包时不应创建副本");
    require(!fs::exists(fixture.root / "worlds/Bedrock level"), "错误选择默认世界");
    entry["version"] = newer;
    require(Json::parse(readFile(fixture.world / bpRefs)) == Json::array({unrelated, entry}), "未保留其他登记或实际版本");
}

void upgrade(std::vector<unsigned char> const& archive) {
    Fixture fixture;
    auto const canonical = fixture.world / bpPath;
    auto const custom = fixture.root / "resource_packs/user-folder";
    auto const olderUnrelated = fixture.root / "behavior_packs/unrelated";
    writeFile(canonical / "manifest.json", manifest(bpId, Version{1, 1, 8}));
    writeFile(canonical / "stale.txt", "old");
    writeFile(custom / "manifest.json", manifest(rpId, Version{1, 9, 9}));
    writeFile(custom / "custom.txt", "keep");
    writeFile(olderUnrelated / "manifest.json", manifest(otherId, Version{9, 0, 0}));
    install(fixture, archive);
    require(!fs::exists(canonical / "stale.txt"), "升级未替换旧目录");
    require(readFile(canonical / "blocks/block.json") == "BP payload", "未升级世界同名旧包");
    require(!fs::exists(fixture.root / bpPath), "升级世界旧同名包后生成重复副本");
    require(readFile(custom / "custom.txt") == "keep", "删除或改写了用户自定义目录");
    require(fs::exists(olderUnrelated / "manifest.json"), "其他包被删除");
    require(Json::parse(readFile(fixture.world / rpRefs)) == Json::array({reference(rpId, bundledRp)}), "升级版本未登记");
}

void ignoreLegacyGlobalPacks(std::vector<unsigned char> const& archive) {
    Fixture fixture;
    auto const globalBp = fixture.root / bpPath / "manifest.json";
    auto const globalRp = fixture.root / rpPath / "manifest.json";
    auto const bp = manifest(bpId, Version{9, 0, 0});
    auto const rp = manifest(rpId, bundledRp);
    writeFile(globalBp, bp);
    writeFile(globalRp, rp);
    writeFile(fixture.world / bpRefs, Json::array({reference(bpId, Version{9, 0, 0})}).dump());
    install(fixture, archive);
    require(readFile(globalBp) == bp && readFile(globalRp) == rp, "改动了全局旧副本");
    require(readFile(fixture.world / bpPath / "blocks/block.json") == "BP payload", "更高全局版阻止了世界 BP 安装");
    require(fs::exists(fixture.world / rpPath / "textures/ghost.png"), "同版本全局版阻止了世界 RP 安装");
    require(Json::parse(readFile(fixture.world / bpRefs)) == Json::array({reference(bpId, bundledBp)}), "未改用世界 BP 版本登记");
    require(Json::parse(readFile(fixture.world / rpRefs)) == Json::array({reference(rpId, bundledRp)}), "未登记世界 RP 版本");
}

void malformedFiles(std::vector<unsigned char> const& archive) {
    for (std::string const& invalid : {std::string("{"), std::string("{}"), std::string()}) {
        Fixture fixture;
        writeFile(fixture.world / rpRefs, invalid);
        writeFile(fixture.world / bpRefs, "[ ]");
        reject(fixture, archive);
        require(readFile(fixture.world / rpRefs) == invalid, "覆盖了无效的登记文件");
        require(readFile(fixture.world / bpRefs) == "[ ]", "失败前改动了有效登记文件");
        require(!fs::exists(fixture.world / bpPath), "登记文件无效时仍写入世界行为包");
    }
    for (std::string const& invalid : {std::string("{"), manifest(otherId, bundledRp), manifest(rpId, {-1, 2, 3})}) {
        Fixture fixture;
        writeFile(fixture.world / rpPath / "manifest.json", invalid);
        reject(fixture, archive);
        require(readFile(fixture.world / rpPath / "manifest.json") == invalid, "覆盖了同名世界目录的无效 manifest");
        require(!fs::exists(fixture.world / bpPath), "世界资源包同名目录有问题时仍写入行为包");
        require(!fs::exists(fixture.world / bpRefs) && !fs::exists(fixture.world / rpRefs), "错误安装改写了世界登记");
    }
    Fixture fixture;
    writeFile(fixture.root / "server.properties", "level-name=../../outside\n");
    reject(fixture, archive);
    require(!fs::exists(fixture.root / "worlds"), "不安全世界名导致创建目录");
}

void malformedArchives() {
    Fixture fixture;
    reject(fixture, {1, 2, 3});
    for (std::string_view const relative : {"../escaped", "C:/target", "AUX.txt", "file:stream", "blocks/BLOCK.json", "blocks/block.json"}) {
        auto entries = validEntries();
        entries.emplace_back(std::string(bpPath) + '/' + std::string(relative), "bad");
        reject(fixture, makeZip(entries));
    }
    auto entries = validEntries();
    entries[1].second = manifest(bpId, {1.5, 1, 9});
    reject(fixture, makeZip(entries));
    entries = validEntries();
    entries[4].first = std::string(rpPath) + "/renamed.json";
    reject(fixture, makeZip(entries));
    require(fs::is_empty(fixture.root), "非法 ZIP 测试修改了服务端根目录");
}

} // namespace

int main(int argc, char** argv) {
    try {
        auto const valid = makeZip(validEntries());
        firstInstall(valid);
        preserveExisting(valid);
        upgrade(valid);
        ignoreLegacyGlobalPacks(valid);
        malformedFiles(valid);
        malformedArchives();
        if (argc == 2) {
            Fixture fixture;
            auto const payload = readFile(fs::path(argv[1]));
            install(fixture, {payload.begin(), payload.end()});
            require(fs::exists(fixture.world / bpRefs) && fs::exists(fixture.world / rpRefs), "发行包未登记");
        }
        std::fputs("pack_install: all isolated tests passed\n", stderr);
        return 0;
    } catch (std::exception const& error) {
        std::fputs(error.what(), stderr);
        std::fputc('\n', stderr);
        return 1;
    }
}
