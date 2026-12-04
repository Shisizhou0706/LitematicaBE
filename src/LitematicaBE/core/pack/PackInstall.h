#pragma once

#include <filesystem>
#include <span>
#include <string>

namespace litematicabe::core::pack {

// 在启动阶段安装投影 BP/RP，并按实际版本登记到 server.properties 选中的世界。
// 失败时返回 false，status 留下原因；调用方不应并发修改包目录或世界登记文件。
bool installProjectionPacks(
    std::filesystem::path const& serverRoot,
    std::span<unsigned char const> archive,
    std::string& status
);

} // namespace litematicabe::core::pack
