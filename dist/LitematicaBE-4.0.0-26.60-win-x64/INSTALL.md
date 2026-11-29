# LitematicaBE 4.0.0（BDS 26.60 线）

## 服务端要求
- Minecraft Bedrock Dedicated Server 1.26.60.x
- LeviLamina 26.60.x（mods/LeviLamina）
- HologramLib 26.60.8（mods/HologramLib，含 holo_core.dll）

## 安装
1. 把 mods/LitematicaBE 放到服务端 mods/ 下；
2. 把 ehavior_packs/LitematicaBE_BP、esource_packs/LitematicaBE_RP 放到服务端对应目录；
3. 把 world_behavior_packs.example.json / world_resource_packs.example.json 的内容
   复制到 worlds/<世界名>/world_behavior_packs.json 与 world_resource_packs.json
   （已有内容时**合并数组**，不要覆盖）；
4. 重启服务端。

## 验证
- 启动日志出现 display path batch-encoder
- /lit probe：通道 batch-encoder、lit:g_* 能解析出 runtime id
- /lit list / /lit load <file> 正常

## 注意
- 本包为 26.60 适配开发版，含 174 子区块拦截 POC（见 docs/upgrade-26.60.md §12）。
- 纯数字文件名请带扩展名（111 不可用，用 111.litematic）。
