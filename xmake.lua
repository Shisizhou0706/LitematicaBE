-- 目标为 BDS 1.26.60 和 LeviLamina 26.60。
-- HologramLib 和子区块编码库可选，缺失时对应显示功能降级。

add_rules("mode.debug", "mode.release")

add_repositories("levimc-repo https://github.com/LiteLDev/xmake-repo.git")

option("levilamina_version")
    set_default("26.60.0")
    set_showmenu(true)
    set_description("LeviLamina 版本（默认 26.60.0）；留空表示使用 xmake-repo 的最新版本")
option_end()

option("hologramlib_dir")
    set_default("hologramlib")
    set_showmenu(true)
    set_description("HologramLib 前置目录（相对仓库根）")
option_end()

local ll_version = get_config("levilamina_version")
if ll_version and ll_version ~= "" then
    add_requires("levilamina " .. ll_version, {configs = {target_type = "server"}})
else
    add_requires("levilamina", {configs = {target_type = "server"}})
end

add_requires("levibuildscript")

-- gzip 解压：BDS 的 Core::Compression::Zlib 没有导出符号，用 miniz 单库解压。
add_requires("miniz")

if not has_config("vs_runtime") then
    set_runtimes("MD")
end

-- HologramLib 前置探测。
local hl_dir_name = get_config("hologramlib_dir")
if not hl_dir_name or hl_dir_name == "" then
    hl_dir_name = "hologramlib"
end

local project_root = os.projectdir()
local hl_dir = project_root .. "/" .. hl_dir_name
local hl_include = nil
if os.isfile(hl_dir .. "/include/hologramlib/HologramLib.h") then
    hl_include = hl_dir .. "/include"
elseif os.isfile(hl_dir .. "/hologramlib/HologramLib.h") then
    hl_include = hl_dir
end
local hl_libdir = hl_dir .. "/lib"

if hl_include then
    print("[LitematicaBE] HologramLib includes: " .. hl_include)
else
    print("[LitematicaBE] HologramLib not found under " .. hl_dir .. ", building without it")
end

target("LitematicaBE")
    add_rules("@levibuildscript/linkrule")
    add_rules("@levibuildscript/modpacker", {
        modName = "LitematicaBE",
        modVersion = "26.60.2",
        modPlatform = "server"
    })

    set_kind("shared")
    set_languages("c++20")
    set_symbols("debug")

    if is_plat("windows") then
        add_defines("NOMINMAX", "UNICODE", "_HAS_CXX23=1")
        set_exceptions("none") -- To avoid conflicts with /EHa.
        add_cxflags(
            "/EHa",
            "/utf-8",
            "/W4",
            "/w44265",
            "/w44289",
            "/w44296",
            "/w45263",
            "/w44738",
            "/w45204"
        )
        add_cxflags(
            "/EHs",
            "-Wno-microsoft-cast",
            "-Wno-invalid-offsetof",
            "-Wno-c++2b-extensions",
            "-Wno-microsoft-include",
            "-Wno-overloaded-virtual",
            "-Wno-ignored-qualifiers",
            "-Wno-missing-field-initializers",
            "-Wno-potentially-evaluated-expression",
            "-Wno-pragma-system-header-outside-header",
            {tools = {"clang_cl"}}
        )
        set_toolchains("clang-cl")
    end

    add_packages("levilamina")
    add_packages("miniz")

    local data_src = path.join(project_root, "resources", "data")

    -- 子区块协议库仅用于编译。缺少时禁用子区块拦截。
    local proto_dir = path.join(os.projectdir(), "..", ".llsdk", "endstone-proto", "install")
    if os.isdir(proto_dir) then
        add_includedirs(path.join(proto_dir, "include"))
        add_linkdirs(path.join(proto_dir, "lib"))
        add_links("bedrock_protocol")
        add_defines("LITEMATICABE_WITH_PROTOCOL=1")
        print("[LitematicaBE] protocol lib: " .. proto_dir)
    else
        add_defines("LITEMATICABE_WITH_PROTOCOL=0")
        print("[LitematicaBE] protocol lib not found under " .. proto_dir .. ", subchunk interceptor disabled")
    end

    if is_plat("windows") then
        add_syslinks("ws2_32")
    end

    add_headerfiles("src/**.h")
    add_files("src/**.cpp")
    add_includedirs("src")

    local pack_rc = path.join(project_root, "build", "embedded", "projection_packs.rc")
    add_files(pack_rc, {always_added = true})
    before_build(function (target)
        os.vrunv("python", {"-B", path.join(project_root, "tools", "embed_projection_packs.py"),
                           path.join(project_root, "resources", "addon"), pack_rc})
    end)

    -- 缺少 HologramLib 时跳过前置链接。
    if hl_include then
        add_defines("LITEMATICABE_WITH_HOLOGRAMLIB=1")
        add_includedirs(hl_include)
        if os.isdir(hl_libdir) then
            add_linkdirs(hl_libdir)
            local linked = 0
            for _, lib in ipairs(os.files(hl_libdir .. "/*.lib")) do
                add_links(path.basename(lib))
                linked = linked + 1
            end
            for _, lib in ipairs(os.files(hl_libdir .. "/*.a")) do
                add_links(path.basename(lib))
                linked = linked + 1
            end
            if linked == 0 then
                print("[LitematicaBE] warning: no .lib/.a in " .. hl_libdir .. ", link will fail")
            end
        else
            print("[LitematicaBE] warning: missing " .. hl_libdir .. ", link will fail")
        end

        -- HologramLib 的导入库不包含批量编码符号，因此随插件分发 holo_core.dll。
    else
        add_defines("LITEMATICABE_WITH_HOLOGRAMLIB=0")
    end

    after_build(function (target)
        if hl_include then
            local src = hl_dir .. "/holo_core.dll"
            if os.isfile(src) then
                local targets = {
                    path.join(target:targetdir(), "holo_core.dll"),
                    path.join(os.projectdir(), "bin", target:name(), "holo_core.dll"),
                }
                for _, dst in ipairs(targets) do
                    local dir = path.directory(dst)
                    if dir and dir ~= "" then
                        os.mkdir(dir)
                    end
                    os.cp(src, dst)
                end
                print("[LitematicaBE] bundled holo_core.dll next to the plugin")
            else
                print("[LitematicaBE] warning: " .. src .. " not found, release will lack the batch encoder")
            end

        end

        -- 只打包运行时读取的映射表。
        local dataDst = path.join(os.projectdir(), "bin", target:name(), "data")
        os.mkdir(dataDst)
        for _, name in ipairs({"export_map.json", "ghost_map_v2.json", "occlusion.json"}) do
            os.cp(path.join(data_src, name), path.join(dataDst, name))
        end
        local javaDst = path.join(dataDst, "java_blockmap")
        os.mkdir(javaDst)
        for _, name in ipairs({"blockmap.json", "state_families.json", "project_rules.json"}) do
            os.cp(path.join(data_src, "java_blockmap", name), path.join(javaDst, name))
        end
    end)
