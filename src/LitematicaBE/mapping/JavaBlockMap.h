#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace litematicabe::mapping {

using StatePair = std::pair<std::string, std::string>;
using StatePairs = std::vector<StatePair>;

struct BedrockBlockState {
    std::string name;
    StatePairs states;
};

class JavaBlockMap {
public:
    enum class Kind { Mapped, Filtered, Dropped, Unmapped, Unavailable };

    struct Result {
        Kind kind{Kind::Unavailable};
        BedrockBlockState primary;
        std::optional<BedrockBlockState> extra;
        std::vector<std::string> unsupportedKeys;
    };

    JavaBlockMap();
    ~JavaBlockMap();
    static JavaBlockMap& getInstance();

    bool load(std::filesystem::path const& directory);
    [[nodiscard]] bool loaded() const { return mIndex != nullptr; }
    [[nodiscard]] std::string const& lastError() const { return mError; }
    [[nodiscard]] Result map(std::string_view name, StatePairs const& properties) const;

private:
    struct Index;
    std::unique_ptr<Index const> mIndex;
    std::string mError;
};

} // namespace litematicabe::mapping
