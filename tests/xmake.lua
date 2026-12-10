-- 在 tests 目录运行 xmake test，一次运行离线 C++ 回归。

rule("lit.test.assertions")
    after_config(function (target)
        if is_mode("release") then
            -- mode.release 先添加 -DNDEBUG，之后再启用测试里的 assert。
            target:add("cxflags", "-UNDEBUG", {force = true})
        end
    end)
rule_end()

add_rules("mode.debug", "mode.release", "lit.test.assertions")
add_requires("miniz", "nlohmann_json")

set_languages("c++20")
add_includedirs("../src")
add_cxflags("/utf-8", {tools = {"cl", "clang_cl"}})

includes(
    "../tools/parse-check",
    "../tools/mcstructure-check",
    "../tools/write-check",
    "../tools/xlsx-check"
)

for _, name in ipairs({
    "box_edges",
    "furnace_chest_ghost",
    "piston_ghost_orientation",
    "redstone_wire_ghost",
    "trapdoor_ghost"
}) do
    target(name)
        set_kind("binary")
        add_files(name .. ".cpp")
        add_tests("default")
    target_end()
end

local surfaceCull = "../src/LitematicaBE/ghost/SurfaceCull.cpp"

target("surface_cull")
    set_kind("binary")
    add_files("surface_cull.cpp", surfaceCull)
    add_tests("default")
target_end()

target("bulk_placement_layers")
    set_kind("binary")
    add_files("bulk_placement_layers.cpp", surfaceCull)
    add_deps("lit_offline_schematic")
    add_tests("default")
target_end()

target("unicode_path")
    set_kind("binary")
    add_files("unicode_path.cpp")
    add_deps("lit_offline_schematic")
    add_tests("default")
target_end()

target("java_block_map")
    set_kind("binary")
    add_files("java_block_map.cpp", "../src/LitematicaBE/mapping/JavaBlockMap.cpp")
    add_packages("nlohmann_json")
    add_tests("default", {runargs = {path.join(os.scriptdir(), "../resources/data/java_blockmap")}})
target_end()

target("pack_install")
    set_kind("binary")
    add_files(
        "pack_install.cpp",
        "../src/LitematicaBE/core/pack/PackArchive.cpp",
        "../src/LitematicaBE/core/pack/PackInstall.cpp"
    )
    add_packages("miniz", "nlohmann_json")
    add_defines("NOMINMAX")
    add_tests("default")
target_end()
