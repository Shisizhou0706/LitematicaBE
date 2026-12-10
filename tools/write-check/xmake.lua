-- 离线校验两种蓝图格式的写入和回读。

add_rules("mode.release")
includes("../offline-schematic.lua")

local repo = path.join(os.scriptdir(), "..", "..")
local src = path.join(repo, "src", "LitematicaBE", "core")

target("lit_write_check")
    set_kind("binary")
    add_deps("lit_offline_schematic")
    add_files(
        "main.cpp",
        path.join(repo, "tests", "native_save_roundtrip.cpp"),
        path.join(src, "nbt", "NbtWriter.cpp"),
        path.join(src, "schematic", "LitematicWriter.cpp"),
        path.join(src, "schematic", "McstructureWriter.cpp")
    )
    add_tests("roundtrip")
target_end()
