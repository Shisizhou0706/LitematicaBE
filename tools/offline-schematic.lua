-- 不依赖 BDS 的蓝图读取代码，供离线工具和 C++ 回归复用。

add_requires("miniz")

local src = path.join(os.scriptdir(), "..", "src")
local core = path.join(src, "LitematicaBE", "core")

target("lit_offline_schematic")
    set_kind("static")
    set_languages("c++20", {public = true})
    add_cxflags("/utf-8", {public = true, tools = {"cl", "clang_cl"}})
    add_includedirs(src, {public = true})
    add_packages("miniz", {public = true})
    add_files(
        path.join(core, "nbt", "NbtTag.cpp"),
        path.join(core, "schematic", "LitematicFile.cpp"),
        path.join(core, "schematic", "McstructureFile.cpp"),
        path.join(core, "util", "TextEncoding.cpp")
    )
target_end()
