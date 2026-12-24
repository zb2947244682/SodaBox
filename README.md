# SodaBox · 汽水盒子

汽水盒子是桌面和移动工具集，另有独立的 GBA 和 NDS 模拟器。仓库提供 Windows 和 Android 共六个应用的源码、资源与构建入口。游戏需自行提供。

| 目录 | 应用 | 在对应目录运行 |
| --- | --- | --- |
| [win-cpp](win-cpp/README.md) | Windows 汽水盒子 | `.\build.cmd core` |
| [win-cpp](win-cpp/RapidGBA.md) | Windows GBA 模拟器 | `.\build.cmd gba` |
| [win-cpp/nds](win-cpp/nds/README.md) | Windows NDS 模拟器 | 在 win-cpp 执行 `.\build.cmd nds` |
| [android-gba](android-gba/README.md) | Android GBA 模拟器 | `.\build.ps1` |
| [android-nds](android-nds/README.md) | Android NDS 模拟器 | `.\build.ps1` |
| [android-core](android-core/README.md) | Android 汽水盒子 | `.\build.ps1` |

## 本地构建

请完整克隆仓库。首次构建需要联网获取依赖。六个应用的构建产物统一输出到 `E:\Soda`，可用 `build.cmd` 的第二个参数、`-DSODA_OUTPUT_DIR`（Windows）或 `-OutputDir`（Android）改写。构建目录中的原始文件仍照常生成，供测试脚本使用。

- Windows 11 x64 需要 Visual Studio 的 C++ 桌面开发工作负载、Windows 11 SDK、CMake、Ninja 和 Python 3。三个目标分别输出 `汽水盒子.exe`、`汽水GBA模拟器.exe` 和 `汽水NDS模拟器.exe`，盒子旁边的 `SodaArchive.dll`、`7-Zip-License.txt` 与各自同名的 `-说明.md` 会一并同步。分发时还需按[构建说明](win-cpp/docs/BUILD.md)携带依赖和许可声明。
- Android 使用 Android Studio JBR，设置 `JAVA_HOME` 和 `ANDROID_HOME`。准备 SDK 37、Build Tools 36.0.0、NDK 28.2.13676358 和 CMake 3.22.1。默认生成调试包，`.\build.ps1 -Variant Release` 生成发布包，用 `E:\FOL\signing` 中的正式材料签名后以 `汽水盒子.apk`、`汽水GBA模拟器.apk`、`汽水NDS模拟器.apk` 输出到 `E:\Soda`。签名目录可用 `-SigningDir` 改写。未签名包仍在各目录的 `app/build/outputs/apk`。
- Android NDS 使用 android-core 的 Gradle Wrapper 和 `:soda`、`:ndscore` 模块。两者引用 android-gba 中的部分共享代码和 ZUI。Android 还会使用 win-cpp 中的图标。Windows 投屏源码位于 `win-cpp/flash/upstream`。另见[联机服务](android-gba/relay/README.md)和[远程控制](win-cpp/remote/README.md)。

## 公开和分发前

本仓库不包含原发布密钥和密码。请在仓库外保管自己的签名材料。原 Android 包名和 Windows 数据目录保留用于兼容。自行发布时请检查包名、更新渠道、服务地址、联系方式和收款二维码。

项目自有代码的开源许可证尚待确定。第三方依赖、模拟器核心、字体、图片和音视频组件需分别核对许可及再分发条件，并保留相应声明。
