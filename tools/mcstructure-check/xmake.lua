--[[
    .mcstructure 读取侧的离线回归工程。

    与 parse-check 同一思路：把不依赖 LeviLamina/BDS 头文件的解析代码单独编成一个 exe，
    直接对真实文件验证「容器变体识别 / NBT 小端解析 / 调色板与两层 block_indices」。

    用法：
      xmake f -y -p windows -a x64 -m release
      xmake -y
      ./build/windows/x64/release/lit_mcstructure_check.exe <file.mcstructure> [...]
]]

add_rules("mode.release")
add_requires("miniz")

local repo = path.join(os.projectdir(), "..", "..")

target("lit_mcstructure_check")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs(path.join(repo, "src"))
    add_files(
        "main.cpp",
        path.join(repo, "src/LitematicaBE/core/nbt/NbtTag.cpp"),
        path.join(repo, "src/LitematicaBE/core/util/TextEncoding.cpp"),
        path.join(repo, "src/LitematicaBE/core/schematic/LitematicFile.cpp"),
        path.join(repo, "src/LitematicaBE/core/schematic/McstructureFile.cpp")
    )
