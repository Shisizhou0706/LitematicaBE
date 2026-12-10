#include "LitematicaBE/core/pack/EmbeddedPacks.h"

#include <Windows.h>

namespace litematicabe::core::pack {
namespace {
constexpr int kProjectionPackResource = 101;
}

std::span<unsigned char const> embeddedProjectionPacks() {
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&kProjectionPackResource), &module)) return {};
    auto const entry = FindResourceW(module, MAKEINTRESOURCEW(kProjectionPackResource), RT_RCDATA);
    if (!entry) return {};
    auto const loaded = LoadResource(module, entry);
    if (!loaded) return {};
    auto const* data = static_cast<unsigned char const*>(LockResource(loaded));
    return data ? std::span{data, SizeofResource(module, entry)} : std::span<unsigned char const>{};
}

} // namespace litematicabe::core::pack
