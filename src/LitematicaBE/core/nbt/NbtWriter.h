#pragma once

#include "LitematicaBE/core/nbt/NbtTag.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace litematicabe::core::nbt {

struct WriteError {
    std::string message;
    [[nodiscard]] bool ok() const { return message.empty(); }
};

// 根标签必须是 Compound。结构非法时返回空数组。
std::vector<std::uint8_t> serialize(Tag const& root, Endian endian);

// miniz 生成裸 deflate，gzip 头和尾由写入器补齐。
std::vector<std::uint8_t> gzipCompress(std::uint8_t const* data, std::size_t size);
std::vector<std::uint8_t> gzipCompress(std::vector<std::uint8_t> const& data);

// 先写临时文件，再替换目标文件。
bool writeFile(std::filesystem::path const& file, std::vector<std::uint8_t> const& bytes, std::string& error);


TagPtr makeCompound();
TagPtr makeList(TagType elementType);

TagPtr makeByte(std::int64_t value);
TagPtr makeShort(std::int64_t value);
TagPtr makeInt(std::int64_t value);
TagPtr makeLong(std::int64_t value);
TagPtr makeFloat(double value);
TagPtr makeDouble(double value);
TagPtr makeString(std::string value);
TagPtr makeByteArray(std::vector<std::uint8_t> values);
TagPtr makeIntArray(std::vector<std::int32_t> values);
TagPtr makeLongArray(std::vector<std::uint64_t> values);

// 同名标签覆盖旧值，空指针忽略。
void put(Tag& compound, std::string key, TagPtr value);

} // namespace litematicabe::core::nbt
