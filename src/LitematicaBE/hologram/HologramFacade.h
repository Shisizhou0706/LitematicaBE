#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace litematicabe::hologram {

enum class DisplayPath {
    None,
    PerCellOverride,
    BatchEncoder,
};

[[nodiscard]] std::string_view toString(DisplayPath path) noexcept;

// 运行时查找批量编码接口，缺失时退回逐格发送。
struct BatchApi {
    using PacketIdFn = std::uint32_t (*)();
    using EncodeFn   = std::int32_t (*)(
        std::int32_t,
        std::int32_t,
        std::int32_t,
        void const*,
        std::size_t,
        std::uint8_t**,
        std::size_t*
    );
    using FreeFn = void (*)(void*);

    PacketIdFn packetId{};
    EncodeFn   encode{};
    FreeFn     free{};

    [[nodiscard]] bool complete() const noexcept {
        return packetId != nullptr && encode != nullptr && free != nullptr;
    }
};

// 编译时链接 HologramLib，运行时还需检测前置 DLL 和批量接口。
class HologramFacade {
public:
    static HologramFacade& getInstance();

    [[nodiscard]] static constexpr bool compiledWithHologramLib() noexcept {
#if defined(LITEMATICABE_WITH_HOLOGRAMLIB)
        return LITEMATICABE_WITH_HOLOGRAMLIB != 0;
#else
        return false;
#endif
    }

    DisplayPath probe();

    // 探测前返回 None。
    [[nodiscard]] DisplayPath path() const noexcept { return mPath; }

    [[nodiscard]] BatchApi const& batchApi();

    [[nodiscard]] bool hasBatchEncoder();

    [[nodiscard]] std::string_view batchEncoderModule() const noexcept { return mEncoderModule; }

    [[nodiscard]] std::string_view describe() const noexcept;

private:
    HologramFacade() = default;

    void resolveBatchApi();

    bool        mProbed{};
    DisplayPath mPath{DisplayPath::None};
    BatchApi    mBatchApi{};
    std::string_view mEncoderModule{"none"};
};

} // namespace litematicabe::hologram
