// 离线验证发布 SDK 的 C++ ABI、miniz 解压/写入和配套映射表。
#include "structgen.h"
#include "structures/NbtIo.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <span>
#include <string>
#include <vector>

#include <miniz/miniz.h>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    structgen::BlockMap map;
    std::string message;
    if (!map.load(std::filesystem::path{argv[1]} / "blockmap.json", message)) {
        std::cerr << message << '\n';
        return 3;
    }
    auto const stair = map.mapStateString("minecraft:cyan_wool_stairs");
    auto const piston = map.mapStateString("minecraft:piston_head[facing=north,type=normal]");
    auto const poppy = map.mapStateString("minecraft:poppy");
    auto const bed = map.mapStateString("minecraft:red_bed[facing=east,part=head,occupied=false]");
    if (stair.name != "minecraft:cyan_wool_stairs" || piston.name != "minecraft:piston_arm_collision"
        || poppy.name != "minecraft:poppy" || bed.name != "minecraft:bed") return 4;

    // 探针实测漏斗六向编号（无朝上）和电锁定位；炉火 ID 由插件适配。
    constexpr std::array faces{"down", "north", "south", "west", "east"};
    constexpr std::array directions{"0", "2", "3", "4", "5"};
    for (std::size_t i = 0; i < faces.size(); ++i) {
        for (bool enabled : {false, true}) {
            auto const target = map.mapStateString(std::string("minecraft:hopper[facing=") + faces[i]
                                                  + ",enabled=" + (enabled ? "true]" : "false]"));
            if (structgen::renderStateString(target.name, target.states) != std::string("minecraft:hopper[facing_direction=")
                + directions[i] + ",toggle_bit=" + (enabled ? "0]" : "1]")) return 7;
        }
    }
    for (std::string const name : {"furnace", "blast_furnace", "smoker"}) {
        for (std::string const direction : {"north", "south", "west", "east"}) {
            auto const inputName = "minecraft:" + name;
            auto const target = map.mapStateString(inputName + "[facing=" + direction + ",lit=true]");
            if (structgen::renderStateString(target.name, target.states) != inputName
                + "[minecraft:cardinal_direction=" + direction + "]") return 8;
        }
    }

    std::array<unsigned char, 256> compressed{};
    constexpr std::array<unsigned char, 3> input{1, 2, 3};
    auto size = static_cast<mz_ulong>(compressed.size());
    if (mz_compress(compressed.data(), &size, input.data(), input.size()) != MZ_OK) return 5;
    namespace sg = rupina::structures;
    std::span const bytes{compressed.data(), size};
    std::vector<std::uint8_t> output;
    if (!sg::decompressNbt(bytes, sg::sniffNbtCompression(bytes), output, message)
        || !std::ranges::equal(output, input)) return 6;
    std::cerr << "StructGen BlockMap ABI OK: names=" << map.nameCount() << " families=" << map.familyCount()
              << " rules=" << map.ruleCount() << "; external miniz round-trip OK\n";
}
