# mcstructure-check

`.mcstructure` **读取侧**的离线回归工程。与 `parse-check` 同一思路：把不依赖 LeviLamina/BDS 头文件的解
析代码单独编成一个小 exe，直接对真实文件验证容器识别与解析结果。

```bash
cd tools/mcstructure-check
xmake f -P . -y -p windows -a x64 -m release
xmake -P . -y
./build/windows/x64/release/lit_mcstructure_check.exe <file.mcstructure> [...]
```

```text
[ok]   test2.mcstructure   container=structure=ByteArray fmt=2 v=18168865 size=15x2x23 cells=690 palette=68 ...
[ok]   test3.mcstructure   container=native             fmt=1 v=18168865 size=1x1x131 cells=131 palette=19 ...
```

## 认的三种容器

| `container` | 形态 | 来源 |
| --- | --- | --- |
| `native` | 根 `structure` 是 Compound | BDS 结构方块导出的标准 `.mcstructure` |
| `gzip` | 整个文件是 gzip 流 | 部分工具链会把整包压掉 |
| `structure=ByteArray` | 根 `structure` 是 ByteArray，根上带 `compression: 1`，内层 zlib/gzip | 早期工具链产物（如 `test2.mcstructure`） |

第三种形态下，`structure` 不是 BDS 认的 Compound，**其它读取器会直接报「缺少 structure」**。本读取器先
`inflateAny` 再按小端 NBT 解析内层，`out.container` 记录命中的变体，便于日志区分。

## 退出码

- `0`：全部文件读通
- `1`：有文件读取失败（打印 `[FAIL] <文件名> -> <错误>`），或没给参数

失败信息直接来自 `readMcstructure`，可用于排查「缺少 size / 缺少 block_palette / 缺少 block_indices /
structure 是压缩字节数组但解压失败」这几类问题。
