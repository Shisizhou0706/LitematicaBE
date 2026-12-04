// .mcstructure 读取侧离线自检：把解析结果打成一行摘要，便于对多个文件批量核对。
//
// 退出码：0 = 全部读通；1 = 有文件读取失败。

#include "LitematicaBE/core/schematic/McstructureFile.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("用法: lit_mcstructure_check <file.mcstructure> [...]\n");
        return 1;
    }

    int failures = 0;
    for (int i = 1; i < argc; ++i) {
        std::filesystem::path const file(argv[i]);
        litematicabe::core::schematic::McstructureFile parsed;
        auto const error = litematicabe::core::schematic::readMcstructure(file, parsed);
        if (!error.ok()) {
            std::printf("[FAIL] %s -> %s\n", file.filename().string().c_str(), error.message.c_str());
            ++failures;
            continue;
        }

        std::size_t liquidCells = 0;
        for (auto const value : parsed.liquids) {
            if (value >= 0) {
                ++liquidCells;
            }
        }

        std::printf(
            "[ok]   %-28s container=%-22s fmt=%lld v=%lld size=%dx%dx%d cells=%zu palette=%zu "
            "surface=%zu liquid=%zu layered=%d entities=%zu posdata=%zu\n",
            file.filename().string().c_str(),
            parsed.container.empty() ? "native" : parsed.container.c_str(),
            static_cast<long long>(parsed.formatVersion),
            static_cast<long long>(parsed.dataVersion),
            parsed.size[0],
            parsed.size[1],
            parsed.size[2],
            parsed.blocks.size(),
            parsed.palette.size(),
            parsed.blocks.size(),
            liquidCells,
            parsed.liquids.empty() ? 0 : 1,
            parsed.entityCount,
            parsed.blockEntityData
        );

        // 前几个调色板条目：确认名字与状态键都按文件原样保留。
        std::size_t const shown = parsed.palette.size() < 4 ? parsed.palette.size() : 4;
        for (std::size_t p = 0; p < shown; ++p) {
            auto const& entry = parsed.palette[p];
            std::printf("         [%zu] %s", p, entry.name.c_str());
            for (auto const& [key, value] : entry.states) {
                std::printf(" %s=%s", key.c_str(), value.c_str());
            }
            std::printf("\n");
        }
    }

    if (failures != 0) {
        std::printf("\n%d 个文件读取失败\n", failures);
        return 1;
    }
    return 0;
}
