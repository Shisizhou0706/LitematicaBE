-- 生成材料表供 check.py 校验，不依赖 BDS。

add_rules("mode.release")
includes("../offline-schematic.lua")

local report = path.join(os.scriptdir(), "..", "..", "src", "LitematicaBE", "core", "report")

target("lit_xlsx_check")
    set_kind("binary")
    add_deps("lit_offline_schematic")
    add_files("main.cpp", path.join(report, "XlsxWriter.cpp"), path.join(report, "MaterialCounter.cpp"))
target_end()
