#pragma once

#include <cstdint>
#include <string>
#include <string_view>

class Player;

namespace litematicabe::ghost {

// BDS 的原始发送接口要求数据包含包头。
class PacketSender {
public:
    static PacketSender& getInstance();

    bool send(::Player& player, std::uint32_t packetId, std::string_view body);

    [[nodiscard]] static std::string withHeader(std::uint32_t packetId, std::string_view body);

    struct Stats {
        std::uint64_t sent{};
        std::uint64_t bytes{};
        std::uint64_t noNetwork{};
        std::uint64_t noPeer{};
    };

    [[nodiscard]] Stats const& stats() const { return mStats; }

private:
    PacketSender() = default;

    Stats mStats{};
};

} // namespace litematicabe::ghost
