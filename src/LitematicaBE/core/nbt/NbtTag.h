#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace litematicabe::core::nbt {

// Litematica 使用大端 NBT，mcstructure 使用小端 NBT。
enum class Endian {
    Big,
    Little,
};

enum class TagType : std::uint8_t {
    End       = 0,
    Byte      = 1,
    Short     = 2,
    Int       = 3,
    Long      = 4,
    Float     = 5,
    Double    = 6,
    ByteArray = 7,
    String    = 8,
    List      = 9,
    Compound  = 10,
    IntArray  = 11,
    LongArray = 12,
};

class Tag;
using TagPtr = std::shared_ptr<Tag>;

// 数组按无符号值保存，供位解包使用。
class Tag {
public:
    TagType type{TagType::End};

    // 空列表也带元素类型，保留该类型才能原样写回。
    TagType listType{TagType::End};

    std::int64_t               intValue{};
    double                     doubleValue{};
    std::string                stringValue;
    std::vector<std::uint8_t>  byteArray;
    std::vector<std::uint64_t> longArray;
    std::vector<TagPtr>        list;
    std::unordered_map<std::string, TagPtr> compound;

    [[nodiscard]] bool isCompound() const noexcept { return type == TagType::Compound; }
    [[nodiscard]] bool isList() const noexcept { return type == TagType::List; }

    [[nodiscard]] Tag const* find(std::string_view key) const;
    [[nodiscard]] std::int64_t asInt(std::int64_t def = 0) const;
    [[nodiscard]] double       asDouble(double def = 0.0) const;
    [[nodiscard]] std::string const& asString() const;
};

struct ParseResult {
    TagPtr      root;
    std::string error;

    [[nodiscard]] bool ok() const { return root != nullptr; }
};

ParseResult parse(std::uint8_t const* data, std::size_t size, Endian endian);

// BDS 未导出压缩接口，文件解压使用 miniz。
ParseResult parseFile(std::filesystem::path const& file, Endian endian = Endian::Big);

// 支持 gzip、zlib 和裸 deflate。解压上限为 256 MiB，失败返回 false。
bool inflateAny(std::uint8_t const* data, std::size_t size, std::string& out);

inline ParseResult parseBigEndian(std::uint8_t const* data, std::size_t size) {
    return parse(data, size, Endian::Big);
}

inline ParseResult parseLittleEndian(std::uint8_t const* data, std::size_t size) {
    return parse(data, size, Endian::Little);
}

} // namespace litematicabe::core::nbt
