#include "LitematicaBE/core/util/TextEncoding.h"

#include <cassert>

int main() {
    namespace util = litematicabe::util;
    auto const* utf8 = u8"选区_🧱.mcstructure";
    std::string const name(reinterpret_cast<char const*>(utf8));
    auto const file = util::fromUtf8(name);
    assert(!file.empty());
    assert(file.extension() == L".mcstructure");
    auto const path = std::filesystem::path(L"schematics") / file;
    assert(util::toUtf8(path.filename()) == name);
    assert(util::fromUtf8(std::string(1, static_cast<char>(0xff))).empty());
}
