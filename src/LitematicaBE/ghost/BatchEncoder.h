#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace litematicabe::ghost {

// 字段布局必须与 HologramLib 的 holo_block_change 一致。
struct HoloBlockChange {
    std::int32_t  x{};
    std::int32_t  y{};
    std::int32_t  z{};
    std::uint32_t runtimeId{};
    std::uint32_t flags{};
    std::uint64_t syncEntity{};
    std::uint32_t syncMessage{};
};

static_assert(sizeof(HoloBlockChange) == 40, "layout must match holo_block_change");
static_assert(offsetof(HoloBlockChange, runtimeId) == 12, "runtime_id offset must match");
static_assert(offsetof(HoloBlockChange, flags) == 16, "flags offset must match");
static_assert(offsetof(HoloBlockChange, syncEntity) == 24, "sync_entity offset must match");

struct EncodedPacket {
    std::uint32_t packetId{};
    std::string   body;
};

// 每包只包含一个子区块，最多 1024 条修改，由 HologramLib 的 C 接口编码。
class BatchEncoder {
public:
    // 虚影需要客户端重算邻接，并按服务端状态显示。
    static constexpr std::uint32_t kUpdateFlags = 0x01 | 0x02;
    static constexpr std::size_t kMaxChangesPerPacket = 1024;

    static BatchEncoder& getInstance();

    [[nodiscard]] bool available();

    // 返回编码成功的包数。零表示编码器不可用或没有有效改动。
    std::size_t encode(std::vector<HoloBlockChange> const& changes, std::vector<EncodedPacket>& outPackets);

    // subX、subY、subZ 是按 16 格对齐的方块坐标。
    bool encodeSubchunk(
        std::int32_t                        subX,
        std::int32_t                        subY,
        std::int32_t                        subZ,
        std::vector<HoloBlockChange> const& changes,
        std::string&                        outBody
    );

    [[nodiscard]] std::uint32_t packetId();

    struct Stats {
        std::uint64_t changes{};
        std::uint64_t packets{};
        std::uint64_t bytes{};
        std::uint64_t failed{};
        std::uint64_t skipped{};
    };

    [[nodiscard]] Stats stats() const { return mStats; }

private:
    BatchEncoder() = default;

    Stats mStats{};
};

} // namespace litematicabe::ghost
