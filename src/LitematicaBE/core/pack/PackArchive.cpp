#include "PackArchive.h"

#include <miniz/miniz.h>

#include <stdexcept>
#include <utility>
#include <vector>

namespace litematicabe::core::pack::detail {
namespace {

constexpr auto maxEntries = 20000;
constexpr auto maxFileBytes = 32u * 1024 * 1024;
constexpr auto maxPayloadBytes = 128u * 1024 * 1024;

struct ZipReader {
    mz_zip_archive zip{};

    explicit ZipReader(std::span<unsigned char const> archive) {
        if (!mz_zip_reader_init_mem(&zip, archive.data(), archive.size(), 0)) {
            throw std::runtime_error("无法打开投影包 ZIP");
        }
    }
    ~ZipReader() { mz_zip_reader_end(&zip); }
    ZipReader(ZipReader const&) = delete;
    ZipReader& operator=(ZipReader const&) = delete;
};

struct ZipEntry {
    std::string path;
    bool directory;
    mz_uint64 size;
};

ZipEntry readEntry(mz_zip_archive& zip, mz_uint index) {
    mz_zip_archive_file_stat stat{};
    if (!mz_zip_reader_file_stat(&zip, index, &stat)) {
        throw std::runtime_error("无法读取投影包 ZIP 条目");
    }
    auto const length = mz_zip_reader_get_filename(&zip, index, nullptr, 0);
    if (length < 2 || length > MZ_ZIP_MAX_ARCHIVE_FILENAME_SIZE) {
        throw std::runtime_error("投影包 ZIP 路径长度无效");
    }
    std::string name(length, '\0');
    if (mz_zip_reader_get_filename(&zip, index, name.data(), length) != length) {
        throw std::runtime_error("无法读取投影包 ZIP 路径");
    }
    name.pop_back();
    bool const directory = name.ends_with('/');
    if (directory) name.pop_back();
    // ZIP 可能携带 Unix 文件类型或 DOS/Windows 重解析点标志。
    constexpr auto unixTypeShift = 16;
    constexpr auto unixTypeMask = 0170000u;
    constexpr auto unixRegular = 0100000u;
    constexpr auto unixDirectory = 0040000u;
    constexpr auto reparsePoint = 0x0400u;
    auto const type = (stat.m_external_attr >> unixTypeShift) & unixTypeMask;
    if ((type != 0 && type != (directory ? unixDirectory : unixRegular))
        || (stat.m_external_attr & reparsePoint) || !stat.m_is_supported
        || directory != static_cast<bool>(stat.m_is_directory)
        || (directory && stat.m_uncomp_size != 0)) {
        throw std::runtime_error("不支持的投影包 ZIP 条目");
    }
    return {std::move(name), directory, stat.m_uncomp_size};
}

struct PathRecord {
    std::string spelling;
    bool directory;
    bool explicitEntry;
};

void recordPath(std::map<std::string, PathRecord>& paths, ZipEntry const& entry) {
    for (std::size_t begin = 0;;) {
        auto const slash = entry.path.find('/', begin);
        auto const last = slash == std::string::npos;
        if (!safeComponent(std::string_view(entry.path).substr(begin, slash - begin))) {
            throw std::runtime_error("投影包 ZIP 包含不安全的路径");
        }
        auto const spelling = entry.path.substr(0, slash);
        PathRecord record{spelling, !last || entry.directory, last};
        auto [it, inserted] = paths.try_emplace(asciiLower(spelling), record);
        if (!inserted) {
            auto& previous = it->second;
            if (previous.spelling != spelling || previous.directory != record.directory
                || (previous.explicitEntry && last)) {
                throw std::runtime_error("投影包 ZIP 包含重复或冲突的路径");
            }
            previous.explicitEntry |= last;
        }
        if (last) return;
        begin = slash + 1;
    }
}

void addEntry(Archive& result, mz_zip_archive& zip, mz_uint index, ZipEntry const& entry) {
    for (std::size_t i = 0; i < specs.size(); ++i) {
        auto const root = std::string(specs[i].category) + '/' + std::string(specs[i].folder);
        if (entry.directory && (entry.path == specs[i].category || entry.path == root)) return;
        if (!entry.path.starts_with(root + '/')) continue;
        if (!entry.directory) {
            std::string contents(static_cast<std::size_t>(entry.size), '\0');
            if (!mz_zip_reader_extract_to_mem(&zip, index, contents.data(), contents.size(), 0)) {
                throw std::runtime_error("无法解压投影包 ZIP 条目: " + entry.path);
            }
            result[i].emplace(entry.path.substr(root.size() + 1), std::move(contents));
        }
        return;
    }
    throw std::runtime_error("投影包 ZIP 包含预期目录之外的条目: " + entry.path);
}

} // namespace

std::string asciiLower(std::string_view value) {
    std::string result(value);
    for (char& ch : result) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return result;
}

bool safeComponent(std::string_view name) {
    if (name.empty() || name.back() == '.' || name.back() == ' ') return false;
    for (unsigned char const ch : name) {
        if (ch < 0x20 || ch == 0x7f || std::string_view("<>:\"/\\|?*").find(ch) != std::string_view::npos) {
            return false;
        }
    }
    auto base = asciiLower(name.substr(0, name.find('.')));
    while (!base.empty() && base.back() == ' ') base.pop_back();
    if (base == "con" || base == "prn" || base == "aux" || base == "nul" || base == "conin$" || base == "conout$") {
        return false;
    }
    if (base.starts_with("com") || base.starts_with("lpt")) {
        auto const suffix = std::string_view(base).substr(3);
        if ((suffix.size() == 1 && suffix[0] >= '0' && suffix[0] <= '9')
            || suffix == "\xC2\xB9" || suffix == "\xC2\xB2" || suffix == "\xC2\xB3") return false;
    }
    return true;
}

Archive readArchive(std::span<unsigned char const> archive) {
    ZipReader reader(archive);
    auto const count = mz_zip_reader_get_num_files(&reader.zip);
    if (count > maxEntries) throw std::runtime_error("投影包 ZIP 条目过多");
    Archive result;
    std::map<std::string, PathRecord> paths;
    mz_uint64 total = 0;
    for (mz_uint i = 0; i < count; ++i) {
        auto const entry = readEntry(reader.zip, i);
        if (entry.size > maxFileBytes || (total += entry.size) > maxPayloadBytes) {
            throw std::runtime_error("投影包 ZIP 解压大小超过限制");
        }
        // 内嵌包使用 ASCII 路径，避免不同文件系统的 Unicode 别名。
        for (unsigned char const ch : entry.path) {
            if (ch >= 0x80) throw std::runtime_error("投影包 ZIP 路径必须使用 ASCII");
        }
        recordPath(paths, entry);
        addEntry(result, reader.zip, i, entry);
    }
    return result;
}

} // namespace litematicabe::core::pack::detail
