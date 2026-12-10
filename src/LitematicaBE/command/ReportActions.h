#pragma once

#include <string>
#include <vector>

class CommandOutput;

namespace litematicabe::ghost {
class ProjectionSession;
}

namespace litematicabe::command::report {

[[nodiscard]] std::vector<std::string> materialRows(ghost::ProjectionSession const& session);

// 从当前投影生成材料表。同名文件会被覆盖。
void exportMaterials(::CommandOutput& output);
void exportMaterials(::CommandOutput& output, ghost::ProjectionSession const& session);

} // namespace litematicabe::command::report
