#include "LitematicaBE/LitematicaBE.h"

#include "LitematicaBE/Version.h"
#include "LitematicaBE/core/pack/EmbeddedPacks.h"
#include "LitematicaBE/core/pack/PackInstall.h"
#include "LitematicaBE/core/place/PlaceConfig.h"
#include "LitematicaBE/core/save/SaveConfig.h"
#include "LitematicaBE/core/save/SaveService.h"
#include "LitematicaBE/core/util/TextEncoding.h"
#include "LitematicaBE/command/LitCommand.h"
#include "LitematicaBE/easyplace/EasyPlace.h"
#include "LitematicaBE/hologram/HologramFacade.h"
#include "LitematicaBE/mapping/BedrockToJava.h"
#include "LitematicaBE/mapping/GhostMap.h"
#include "LitematicaBE/mapping/JavaBlockMap.h"
#include "LitematicaBE/printer/Printer.h"
#include "LitematicaBE/selection/SwordTool.h"
#include "LitematicaBE/ui/Menu.h"
#include "LitematicaBE/ui/SwordTrigger.h"
#include "LitematicaBE/ghost/DispatchQueue.h"
#include "LitematicaBE/ghost/BlockHook.h"
#include "LitematicaBE/ghost/ProjectionManager.h"
#include "LitematicaBE/ghost/ProjectionLimits.h"
#include "LitematicaBE/ghost/ShareSwitch.h"
#include "LitematicaBE/web/UploadServer.h"

#include "ll/api/mod/RegisterHelper.h"

#include <filesystem>
#include <stdexcept>
#include <system_error>

namespace litematicabe {

LitematicaBE& LitematicaBE::getInstance() {
    static LitematicaBE instance;
    return instance;
}

bool LitematicaBE::load() {
    auto& self   = getSelf();
    auto& logger = self.getLogger();

    // 日志一律用英文：Windows 控制台默认 GBK 代码页。
    // 面向玩家的命令回显仍然用中文（游戏内是 UTF-8，显示正常）。
    logger.info("LitematicaBE {} loading (target baseline: {})", kVersion, kTargetBaseline);

    // 目录准备：数据（解析缓存 / 投影会话）、配置、日志都落在模组目录下，
    // 卸载或重装插件时不会牵连世界存档。
    std::error_code ec;
    std::filesystem::create_directories(self.getDataDir(), ec);
    if (ec) {
        logger.error("failed to create data dir: {} ({})", util::toUtf8(self.getDataDir()), ec.message());
        return false;
    }
    std::filesystem::create_directories(self.getConfigDir(), ec);
    if (ec) {
        logger.error("failed to create config dir: {} ({})", util::toUtf8(self.getConfigDir()), ec.message());
        return false;
    }

    // 投影文件目录：/lit load 的相对路径落点。
    auto const schematicsDir = self.getModDir() / "schematics";
    std::filesystem::create_directories(schematicsDir, ec);
    if (ec) {
        logger.warn("failed to create schematics dir: {} ({})", util::toUtf8(schematicsDir), ec.message());
    } else {
        logger.info("put .litematic/.mcstructure files here: {}", util::toUtf8(schematicsDir));
    }

    auto const serverRoot = std::filesystem::current_path(ec);
    std::string packStatus;
    if (ec) {
        logger.warn("无法获取服务器目录：{}", ec.message());
    } else if (core::pack::installProjectionPacks(serverRoot, core::pack::embeddedProjectionPacks(), packStatus)) {
        logger.info("投影包：{}", packStatus);
    } else {
        logger.warn("投影包未能自动安装：{}", packStatus);
    }

    // 尽早挂上 BlockSource 捕获：世界加载时会大量调用 BlockSource 的虚函数，
    // 挂得越早越可能在世界空闲（无玩家）时就拿到一个可用实例。
    if (!ghost::installBlockSourceCapture()) {
        logger.warn("block source capture hook FAILED to install");
    }

    logger.info("LitematicaBE loaded");
    return true;
}

bool LitematicaBE::enable() {
    auto& logger = getSelf().getLogger();

    auto& hologram    = hologram::HologramFacade::getInstance();
    auto  displayPath = hologram.probe();
    if (displayPath == hologram::DisplayPath::None) {
        logger.warn("LitematicaBE enabled, display path UNAVAILABLE: {}", hologram.describe());
        //HologramLib: not compiled in (hologramlib/ missing at build time) 即构建时缺少 holigramlib/
        //HologramLib: plugin not loaded (HologramLib.dll not in process) 即运行时缺少 HologramLib.dll 前置
    } else {
        logger.info(
            "LitematicaBE enabled, display path {}: {}",
            hologram::toString(displayPath),
            hologram.describe()
        );
    }

    // 直接放置（config/place.json）：默认要求创造模式、不要求管理员。读失败依据默认值。
    {
        std::string placeError;
        if (!core::place::loadOptions(placeError)) {
            logger.warn("place config NOT loaded ({}): /lit place uses defaults (creative only)", placeError);
        }
    }

    // 投影共享（config/share.json）：默认全体共享。读失败依据默认值。
    ghost::share::load();

    // 投影的两处方块数上限（config/projection.json）：
    // maxLoadBlocks 是 load 单次收集上限，maxPlaceBlocks 是 place 单次写入上限。读失败依据默认值（50w / 50w）。
    {
        std::string limitsError;
        if (!ghost::limits::loadOptions(limitsError)) {
            logger.warn(
                "projection limits NOT loaded ({}): /lit load uses 500000, /lit place uses 500000",
                limitsError
            );
        }
    }

    command::registerLitCommand();

    // 映射表是投影加载的前提；启动时就加载。
    auto& ghostMap = mapping::GhostMap::getInstance();
    if (ghostMap.ensureLoaded()) {
        logger.info("ghost map loaded: {} block entries", ghostMap.stats().blocks);
    } else {
        logger.warn("ghost map NOT loaded ({}): /lit load will fail", ghostMap.lastError());
    }

    auto& javaMap = mapping::JavaBlockMap::getInstance();
    if (!javaMap.load(getSelf().getModDir() / "data" / "java_blockmap")) {
        logger.error("Java block mapping load failed: {}", javaMap.lastError());
    }

    // 内置上传页：默认只监听 127.0.0.1，token 在 config/upload.json。
    auto& upload = web::UploadServer::getInstance();
    if (upload.start()) {
        logger.info("upload page: {} (token in config/upload.json)", upload.url());
    } else {
        logger.info("upload page disabled: {}", upload.lastError());
    }

    // 方块变化监听：投影格实际方块被破坏后补回 ghost 方块。
    try {
        ghost::ProjectionManager::getInstance().start();
    } catch (std::exception const& e) {
        logger.error("projection manager listeners FAILED: {}", e.what());
    } catch (...) {
        logger.error("projection manager listeners FAILED: unknown exception");
    }

    // 轻松放置：挂 Player::useItem（拿玩家上下文）+ 给 $setBlock 装前置过滤。
    if (!easyplace::install()) {
        logger.error("easyplace hook FAILED to install");
    }

    // 投影打印机：不挂 hook，只起一条按 config/printer.json 节拍的定时器；没人 printer 时整轮空转（一次判断即返回）。
    if (!printer::install()) {
        logger.error("printer FAILED to initialise");
    }

    // 投影保存（save）：配置 + 基岩→Java 反查表 + 木剑选点。
    {
        std::string saveError;
        if (!core::save::loadOptions(saveError)) {
            logger.warn("save config NOT loaded ({}): /lit save uses defaults (mcstructure)", saveError);
        }

        auto& bedrockToJava = mapping::BedrockToJava::getInstance();
        if (!bedrockToJava.loadFromModDir()) {
            logger.warn("export map NOT loaded ({}): .litematic export relies on builtin rules", bedrockToJava.lastError());
        }

        if (!selection::install()) {
            logger.error("selection FAILED to install (easyplace useOn hook missing)");
        }

        // 无人值守自检（环境变量 LITEMATICABE_SELF_TEST）：没有客户端时的唯一验证通道。
        if (core::save::runSelfTestFromEnv()) {
            logger.info("self-test scheduled from LITEMATICABE_SELF_TEST (runs ~10s after enable)");
        }
    }

    // 木剑面板
    if (!ui::install()) {
        logger.error("wooden sword menu FAILED to install (no event emitter and swing hook missing)");
    }
    return true;
}

bool LitematicaBE::disable() {
    // 面板先摘：它依赖会话/选区状态，反过来卸载会把过期指针留在表单回调里。
    ui::uninstall();
    // 选区线框是全局形状，先收回再停投影管理器（顺序反了会把线留在客户端）。
    selection::uninstall();
    printer::uninstall();
    try {
        ghost::ProjectionManager::getInstance().stop();
    } catch (...) {
    }
    web::UploadServer::getInstance().stop();
    getSelf().getLogger().info("LitematicaBE disabled");
    return true;
}

} // namespace litematicabe

LL_REGISTER_MOD(litematicabe::LitematicaBE, litematicabe::LitematicaBE::getInstance());
