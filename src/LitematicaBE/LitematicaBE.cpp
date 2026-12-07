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

    // Windows 控制台可能使用 GBK，日志用英文。
    logger.info("LitematicaBE {} loading (target baseline: {})", kVersion, kTargetBaseline);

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

    // 在世界加载前安装捕获钩子，方便空服时取得 BlockSource。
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
    } else {
        logger.info(
            "LitematicaBE enabled, display path {}: {}",
            hologram::toString(displayPath),
            hologram.describe()
        );
    }

    {
        std::string placeError;
        if (!core::place::loadOptions(placeError)) {
            logger.warn("place config NOT loaded ({}): /lit place uses defaults (creative only)", placeError);
        }
    }

    ghost::share::load();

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

    auto& ghostMap = mapping::GhostMap::getInstance();
    if (ghostMap.ensureLoaded()) {
        logger.info("ghost map loaded: {} block entries", ghostMap.stats().blocks);
    } else {
        logger.warn("ghost map NOT loaded ({}): /lit load will fail", ghostMap.lastError());
    }

    auto& javaMap = mapping::JavaBlockMap::getInstance();
    if (!javaMap.load(getSelf().getModDir() / "data" / "java_blockmap")) {
        logger.error("Java block mapping load failed: {}", javaMap.lastError());
    } else {
        logger.info("Java block mapping loaded");
    }

    auto& upload = web::UploadServer::getInstance();
    if (upload.start()) {
        logger.info("upload page: {} (token in config/upload.json)", upload.url());
    } else {
        logger.info("upload page disabled: {}", upload.lastError());
    }

    try {
        ghost::ProjectionManager::getInstance().start();
    } catch (std::exception const& e) {
        logger.error("projection manager listeners FAILED: {}", e.what());
    } catch (...) {
        logger.error("projection manager listeners FAILED: unknown exception");
    }

    if (!easyplace::install()) {
        logger.error("easyplace hook FAILED to install");
    }

    if (!printer::install()) {
        logger.error("printer FAILED to initialise");
    }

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

        // 仅设置 LITEMATICABE_SELF_TEST 时启用无人值守自检。
        if (core::save::runSelfTestFromEnv()) {
            logger.info("self-test scheduled from LITEMATICABE_SELF_TEST (runs ~10s after enable)");
        }
    }

    if (!ui::install()) {
        logger.error("wooden sword menu FAILED to install (no event emitter and swing hook missing)");
    }
    return true;
}

bool LitematicaBE::disable() {
    // 先注销表单，避免回调访问已卸载的会话或选区。
    ui::uninstall();
    // 停止投影管理器前先收回全局选区线框。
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
