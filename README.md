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

**Windows EXE 打包原则**　构建前强制结束当前目标在构建目录和指定输出目录中的所有运行实例，包括无须重新链接的增量构建。不会提示保存，未保存的游戏进度和编辑内容会丢失。请在打包前保存。权限不足时 Windows 会请求管理员授权，无法结束时停止构建。

Windows 汽水盒子每次通过 `build.cmd core` 打包（含增量打包）时，必须在构建成功并同步 EXE 和说明后，从指定输出目录启动 `汽水盒子.exe`，即使打包前未运行。启动需要管理员权限，拒绝授权或启动失败时打包命令报错。

Windows 上的构建脚本统一使用系统 `%TEMP%` 存放一次性文件和目录，包括版本信息草稿、签名密码副本和 MSIX 打包目录，用完即清理。请保持该目录可写。构建工具管理的增量缓存、中间产物和正式输出仍保留在各自的目录。

请完整克隆仓库。首次构建需要联网获取依赖。六个应用的构建产物统一输出到 `E:\Soda`，可用 `build.cmd` 的第二个参数、`-DSODA_OUTPUT_DIR`（Windows）或 `-OutputDir`（Android）改写。构建目录中的原始文件仍照常生成，供测试脚本使用。

- Windows 11 x64 需要 Visual Studio 的 C++ 桌面开发工作负载、Windows 11 SDK、CMake、Ninja 和 Python 3。三个目标分别输出 `汽水盒子.exe`、`汽水GBA模拟器.exe` 和 `汽水NDS模拟器.exe`，各自同名的 `-说明.md` 会一并同步。`SodaArchive.dll` 和 `7-Zip-License.txt` 仅保留在 `win-cpp/build`。分发时还需按[构建说明](win-cpp/docs/BUILD.md)携带依赖和许可声明。
- Android 使用 Android Studio JBR，设置 `JAVA_HOME` 和 `ANDROID_HOME`。准备 SDK 37、Build Tools 36.0.0、NDK 28.2.13676358 和 CMake 3.22.1。默认生成调试包，`.\build.ps1 -Variant Release` 生成发布包并签名，输出 `汽水盒子.apk`、`汽水GBA模拟器.apk`、`汽水NDS模拟器.apk` 到 `E:\Soda`。未签名包仍在各目录的 `app/build/outputs/apk`。
- Android NDS 使用 android-core 的 Gradle Wrapper 和 `:soda`、`:ndscore` 模块。两者引用 android-gba 中的部分共享代码和 ZUI。Android 还会使用 win-cpp 中的图标。Windows 投屏源码位于 `win-cpp/flash/upstream`。另见[联机服务](android-gba/relay/README.md)和[远程控制](win-cpp/remote/README.md)。

### Android 签名文件

签名材料放在仓库外，默认目录 `E:\FOL\signing\android`，可用 `.\build.ps1 -SigningDir <目录>` 或 `tools/publish-apk.ps1 -SigningDir` 改写。三个文件缺一不可：

| 文件 | 用于 | 别名 | 密码 |
| --- | --- | --- | --- |
| `debug.keystore` | 汽水盒子（`com.jdjy.litebox`） | `androiddebugkey` | `android`，Android 调试库的固定默认值 |
| `RapidGBA.p12` | 汽水GBA模拟器（`com.jdjy.rapidgba`）与汽水NDS模拟器（`com.jdjy.soda`） | `rapidgba` | 见下一行 |
| `RapidGBA.p12.password` | 存放上表的库密码与密钥密码，单行，两者相同 | — | 文件内容即密码 |

签名后脚本会用 `apksigner verify --print-certs` 核对证书 SHA-256，与既有发布版本不符即中止，不写入输出目录：

- 汽水盒子：`fc61247a43000371fc7d4e5325136393d7e32857d28c93693ce94b04908df9fd`
- 汽水GBA模拟器、汽水NDS模拟器：`ec6dd3f5a49e498e27c9a6343ea27347fda55d83e9e448fadb297e73124df226`

换机或恢复签名材料用同目录的 `AndroidSigning.ps1`，`pwsh -NoProfile -File AndroidSigning.ps1 Verify` 可只读核对两份证书。该目录已在 `.gitignore` 中排除，请勿提交，也不要放进 APK、用户下载包或公开镜像。

## 公开和分发前

本仓库不包含原发布密钥和密码，签名材料按[上文](#android-签名文件)放在仓库外。原 Android 包名和 Windows 数据目录保留用于兼容。自行发布时请检查包名、更新渠道、服务地址、联系方式和收款二维码。

项目自有代码的开源许可证尚待确定。第三方依赖、模拟器核心、字体、图片和音视频组件需分别核对许可及再分发条件，并保留相应声明。
