# StructGen SDK（PistonAB）

使用公开的 [v1.0.1 Windows x64 Release SDK](https://github.com/Cascatelle/StructGen/releases/tag/v1.0.1)，提交 `827c4aa678011470653ec999517527179f00641f`。发布 ZIP 的 SHA-256 为 `214c2fd96728a1577e22f66115ce3e3c0c1bbd4c19c26c2d57a5f1d94a891a88`；将其解压至本项目旁的 `StructGen-1.0.1` 目录。构建不自动下载 SDK，也不读取 `StructGen` 源码工作树。若本机的 `StructGen.lib` 已裁剪过，工具只接受 SHA-256 同官方原件的 `StructGen.original.lib`；不会写入 SDK 目录。公开头、归档和数据指纹都锁定在 `prepare_sdk.py`。

ABI：clang-cl、Windows x64、C++20、Release `/MD`（`_ITERATOR_DEBUG_LEVEL=0`）。生产构建继续使用 LeviLamina 提供的 fmt 11.2.0；SDK 的 JSON 编译依赖为 nlohmann_json 3.12.0。裁剪发布归档的一个 miniz 对象后，NBT 解压和本插件压缩写入统一用插件的 miniz，避免重复定义。

在项目根目录可离线手动校验并准备归档：

```powershell
python -B tools/structgen/prepare_sdk.py ../StructGen-1.0.1 resources/data/structgen/blockmap build/structgen-link/StructGenProjection.lib
```

在 x64 Native Tools 环境中，可用本机 xmake 包缓存里的 fmt 11.2.0、nlohmann_json 3.12.0 和 miniz 3.1.1 做独立 ABI 测试。将下列 `$fmt`、`$json`、`$miniz` 设为各包的安装目录（含 `include`，fmt 和 miniz 还含 `lib`）。不需要 BDS 或完整插件构建。

```powershell
clang-cl /nologo /MD /std:c++20 /utf-8 /DNDEBUG /EHsc `
  /I../StructGen-1.0.1/include "/I$fmt/include" "/I$json/include" "/I$miniz/include" `
  tools/structgen/abi_smoke.cpp build/structgen-link/StructGenProjection.lib `
  "$fmt/lib/fmt.lib" "$miniz/lib/miniz.lib" /Fo:build/structgen-link/abi_smoke.obj /Fe:build/structgen-link/abi_smoke.exe
./build/structgen-link/abi_smoke.exe resources/data/structgen/blockmap
```

配套运行时表及本地覆盖见 [运行期映射表来源](../../resources/data/structgen/README.md)。
