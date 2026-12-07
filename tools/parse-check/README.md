# parse-check — `.litematic` 解析回归

`lit_parse_check` 使用[共享蓝图读取库](../offline-schematic.lua)解析 gzip 压缩的 `.litematic`。配套的 `check.py` 逐格校验方块坐标、名称和属性。

## 跑法

从仓库根目录执行。仓库已包含 `mini` 测例，修改生成器后可在 `tools/` 下运行 `python -B -m lit_tools fixture` 重建。

```powershell
cd tools/parse-check
xmake f -P . -y -p windows -a x64 -m release
xmake -P . -y
python -B check.py
```

期望输出：

```
[ok] mini.litematic：17 个方块一致
```

## 加测例

改 `tools/lit_tools/fixture.py` 的 `build_fixture()`（尺寸、调色板、方块摆放），重新 `python -m lit_tools fixture` 即可。
`check.py` 会跳过没有同名 `.expected.json` 的蓝图。最小测例覆盖跨 long 解包、多个调色板项、带属性的方块和空气跳过。
