--[[
    LitematicaBE — Minecraft Bedrock 服务端投影插件（LeviLamina 原生模组）

    目标基线
      BDS          1.26.60.x（协议 2225）
      LeviLamina   26.60.x
    前置
      HologramLib  26.60.8 line: headers + import lib + holo_core.dll under hologramlib/ (gitignored; see README)
                    Missing it builds a no-prerequisite variant that degrades at runtime.
      Protocol     bedrock-protocol static lib (174/175 subchunk codec): ..\.llsdk\endstone-proto\install

    构建
      xmake f -c -y -p windows -a x64 -m release
      xmake -y
]]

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

-- levilamina → cpr[ssl=y] → libcurl{libssh2=true, zlib=true} → zlib
-- libssh2 预编译包(vc14.42)链接的是 zlib 1.3.1，而 libcurl 的 zlib 依赖被解析成
-- latest(1.4)，导致 libcurl 源码构建时 ninja 引用「未安装的 zlib 1.3.1」路径。
-- add_requireconfs 无法锁定 cpr 的(动态 on_load 注入的) libcurl 依赖，因此改为在
-- CI 的 build.yml 里预装 zlib 1.3.1（见 Warm zlib 1.3.1 step）。

add_requires("levibuildscript")

-- gzip 解压：BDS 的 Core::Compression::Zlib 没有导出符号，用 miniz 单库解压。
add_requires("miniz")

if not has_config("vs_runtime") then
    set_runtimes("MD")
end

-- HologramLib 前置探测。两种常见布局都认：
--   hologramlib/include/hologramlib/*.h
--   hologramlib/hologramlib/*.h
-- 只有真的看到 hologramlib/HologramLib.h 才算找到了前置，避免空目录误判。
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
    -- 方块映射改由 StructGen 的新表驱动（见 src/LitematicaBE/mapping/StructGenMap.*）。
    -- LITEMATICABE_PISTON_AB 只保留为活塞 A/B 实验开关：默认 0，主线走 /lit 与完整放置语义；
    -- 需要单独比对活塞映射时把它改成 1 再构建，届时命令前缀会变为 /litab。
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

    -- 固定 Windows x64 Release SDK（clang-cl / C++20 / MD，fmt 由 LeviLamina 提供）。
    -- 不链接可变的 ../StructGen 工作树；构建前校验发布归档、头文件和配套表。
    local sg_dir = path.join(project_root, "..", "StructGen-1.0.1")
    local sg_data = path.join(project_root, "resources", "data", "structgen", "blockmap")
    local sg_link_dir = path.join(project_root, "build", "structgen-link")
    add_includedirs(path.join(sg_dir, "include"))
    add_linkdirs(sg_link_dir)
    add_links("StructGenProjection")
    add_defines("LITEMATICABE_WITH_STRUCTGEN=1", "LITEMATICABE_PISTON_AB=0")

    -- 协议库（EndstoneMC/bedrock-protocol 的静态库）：174/175 子区块包的编码器。
    -- 编译期依赖，不随插件分发；缺目录则不启用（POC 关闭，回落 172 通道）。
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

    -- 内置上传服务用 Winsock。
    if is_plat("windows") then
        add_syslinks("ws2_32")
    end

    add_headerfiles("src/**.h")
    add_files("src/**.cpp")
    add_includedirs("src")

    local pack_rc = path.join(project_root, "build", "embedded", "projection_packs.rc")
    add_files(pack_rc, {always_added = true})
    before_build(function (target)
        import("core.project.config")
        if target:plat() ~= "windows" or target:arch() ~= "x64" or config.mode() ~= "release" then
            raise("StructGen v1.0.1 SDK requires Windows x64 Release")
        end
        local runtime = config.get("vs_runtime")
        if runtime and runtime ~= "MD" then
            raise("StructGen v1.0.1 SDK requires the MD runtime")
        end
        os.vrunv("python", {"-B", path.join(project_root, "tools", "structgen", "prepare_sdk.py"),
                           sg_dir, sg_data, path.join(sg_link_dir, "StructGenProjection.lib")})
        os.vrunv("python", {"-B", path.join(project_root, "tools", "embed_projection_packs.py"),
                           path.join(project_root, "resources", "addon"), pack_rc})
    end)

    -- HologramLib：编译期直链（前置缺失时只定义宏，不 include 也不链接）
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

        -- 批量编码器（holo_core_encode_update_subchunk_blocks / holo_free）只在 holo_core.dll 里，
        -- HologramLib.lib 没有这些导入符号。按发布约定随插件分发这个 DLL；
        -- 同时把运行期映射表放进 data/，插件启动时从模组目录读。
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

        -- 映射数据与 HologramLib 无关；单独放入打包目录供模组启动时读取。
        local dataDst = path.join(os.projectdir(), "bin", target:name(), "data")
        os.mkdir(dataDst)
        local dataFiles = os.files(path.join(project_root, "resources", "data", "*.json"))
        for _, file in ipairs(dataFiles) do
            os.cp(file, path.join(dataDst, path.filename(file)))
        end
        if #dataFiles == 0 then
            print("[LitematicaBE] warning: no resources/data/*.json (run lit-tools mapgen / occlusion)")
        end
        local sgDst = path.join(dataDst, "structgen", "blockmap")
        os.mkdir(sgDst)
        for _, name in ipairs({"blockmap.json", "state_families.json", "bedrock_states.json", "j2b_states.json"}) do
            os.cp(path.join(sg_data, name), path.join(sgDst, name))
        end
        print("[LitematicaBE] copied verified structgen blockmap -> " .. sgDst)
    end)
