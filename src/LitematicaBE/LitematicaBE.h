#pragma once

#include "ll/api/mod/NativeMod.h"

namespace litematicabe {

class LitematicaBE {

public:
    static LitematicaBE& getInstance();

    LitematicaBE() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }

    // 返回值为True if the mod is loaded successfully.
    bool load();

    // 返回值为True if the mod is enabled successfully.
    bool enable();

    // 返回值为True if the mod is disabled successfully.
    bool disable();

private:
    ll::mod::NativeMod& mSelf;
};

} // namespace litematicabe
