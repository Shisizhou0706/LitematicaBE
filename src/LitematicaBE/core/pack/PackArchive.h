#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>

namespace litematicabe::core::pack::detail {

struct PackSpec {
    std::string_view category;
    std::string_view folder;
    std::string_view registration;
};

inline constexpr std::array specs{
    PackSpec{"behavior_packs", "LitematicaBE_BP", "world_behavior_packs.json"},
    PackSpec{"resource_packs", "LitematicaBE_RP", "world_resource_packs.json"},
};
inline constexpr auto manifestName = "manifest.json";

using Payload = std::map<std::string, std::string, std::less<>>;
using Archive = std::array<Payload, specs.size()>;

Archive readArchive(std::span<unsigned char const> archive);
bool safeComponent(std::string_view name);
std::string asciiLower(std::string_view value);

} // namespace litematicabe::core::pack::detail
