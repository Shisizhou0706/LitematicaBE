-- 离线校验蓝图解析，不依赖 BDS。

add_rules("mode.release")
includes("../offline-schematic.lua")

target("lit_parse_check")
    set_kind("binary")
    add_deps("lit_offline_schematic")
    add_files("main.cpp")
target_end()
