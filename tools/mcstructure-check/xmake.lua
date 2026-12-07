-- 离线校验 mcstructure 的容器、调色板和两层方块。

add_rules("mode.release")
includes("../offline-schematic.lua")

target("lit_mcstructure_check")
    set_kind("binary")
    add_deps("lit_offline_schematic")
    add_files("main.cpp")
target_end()
