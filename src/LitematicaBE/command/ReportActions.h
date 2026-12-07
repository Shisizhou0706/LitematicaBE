#pragma once

class CommandOutput;

namespace litematicabe::command::report {

// 从当前投影生成材料表。同名文件会被覆盖。
void exportMaterials(::CommandOutput& output);

} // namespace litematicabe::command::report
