# SodaBox · 汽水盒子

汽水盒子是桌面和移动工具集，另有 Windows 和 Android 两版汽水游戏厅，涵盖 GBA、NDS、PSP、PS2、NES、SFC、PSX 和 PS3。仓库提供 Windows 和 Android 共四个应用的源码、资源与构建入口。游戏需自行提供。游戏厅内置 GBA、NDS、PSP、PS2、NES、PSX、SFC。仅 PS3 单独分发。PC 端按需安装自行编译的 .sodacore 签名包，安卓端通过独立 APK 安装核心，详见[分开构建与增量发布](android-arcade/README.md#分开构建与增量发布)。

| 目录 | 应用 | 在对应目录运行 |
| --- | --- | --- |
| [win-cpp](win-cpp/README.md) | Windows 汽水盒子 | `.\build.cmd core` |
| [win-cpp](win-cpp/RapidGBA.md) | Windows 汽水游戏厅 | `.\build.cmd arcade` |
| [android-arcade](android-arcade/README.md) | Android 汽水游戏厅（GBA、NDS、PSP、PS2、NES、SFC、PSX 和实验性 PS3） | `.\build.ps1` |
| [android-core](android-core/README.md) | Android 汽水盒子 | `.\build.ps1` |

## 本地构建

**Windows EXE 打包原则**　构建前强制结束当前目标在构建目录和指定输出目录中的所有运行实例，包括无须重新链接的增量构建。不会提示保存，未保存的游戏进度和编辑内容会丢失。请在打包前保存。权限不足时 Windows 会请求管理员授权，无法结束时停止构建。

Windows 汽水盒子每次通过 `build.cmd core` 打包（含增量打包）时，必须在构建成功并同步 EXE 和说明后，从指定输出目录启动 `汽水盒子.exe`，即使打包前未运行。启动需要管理员权限，拒绝授权或启动失败时打包命令报错。

Windows 上的构建脚本统一使用系统 `%TEMP%` 存放一次性文件和目录，包括版本信息草稿、签名密码副本和 MSIX 打包目录，用完即清理。请保持该目录可写。构建工具管理的增量缓存、中间产物和正式输出仍保留在各自的目录。

请完整克隆仓库。首次构建需要联网获取依赖。四个应用的构建产物统一输出到 `E:\Soda`，可用 `build.cmd` 的第二个参数、`-DSODA_OUTPUT_DIR`（Windows）或 `-OutputDir`（Android）改写。构建目录中的原始文件仍照常生成，供测试脚本使用。

- Windows 11 x64 需要 Visual Studio 的 C++ 桌面开发工作负载、Windows 11 SDK、CMake、Ninja 和 Python 3。两个目标分别输出 `汽水盒子.exe`、`汽水游戏厅.exe`，各自同名的 `-说明.md` 会一并同步。汽水盒子单文件 EXE 已内嵌 7-Zip 解压组件及许可文本。
- Android 使用 Android Studio JBR，设置 `JAVA_HOME` 和 `ANDROID_HOME`。准备 SDK 37、Build Tools 36.0.0、NDK 28.2.13676358 和 CMake 3.22.1。默认生成调试包，`.\build.ps1 -Variant Release` 生成发布包并签名，输出 `汽水盒子.apk`、`汽水游戏厅.apk` 到 `E:\Soda`。未签名包仍在各目录的 `app/build/outputs/apk`。
- 汽水游戏厅通过 android-arcade/ndscore 构建 NDS 核心。安卓盒子使用 Windows 的 `lite.ico`，两端游戏厅共用安卓的 `soda_pad.png`，详见[图标维护说明](win-cpp/icons/README.md)。Windows 投屏源码位于 `win-cpp/flash/upstream`。另见[联机服务](android-arcade/relay/README.md)和[远程控制](win-cpp/remote/README.md)。

### Android 签名文件

签名材料放在仓库外，默认目录 `E:\FOL\signing\android`，可用 `.\build.ps1 -SigningDir <目录>` 或 `tools/publish-apk.ps1 -SigningDir` 改写。三个文件缺一不可：

| 文件 | 用于 | 别名 | 密码 |
| --- | --- | --- | --- |
| `debug.keystore` | 汽水盒子（`com.jdjy.litebox`） | `androiddebugkey` | `android`，Android 调试库的固定默认值 |
| `RapidGBA.p12` | 汽水游戏厅（`com.jdjy.rapidgba`） | `rapidgba` | 见下一行 |
| `RapidGBA.p12.password` | 存放上表的库密码与密钥密码，单行，两者相同 | — | 文件内容即密码 |

签名后脚本会用 `apksigner verify --print-certs` 核对证书 SHA-256，与既有发布版本不符即中止，不写入输出目录：

- 汽水盒子：`fc61247a43000371fc7d4e5325136393d7e32857d28c93693ce94b04908df9fd`
- 汽水游戏厅：`ec6dd3f5a49e498e27c9a6343ea27347fda55d83e9e448fadb297e73124df226`

换机或恢复签名材料用同目录的 `AndroidSigning.ps1`，`pwsh -NoProfile -File AndroidSigning.ps1 Verify` 可只读核对两份证书。该目录已在 `.gitignore` 中排除，请勿提交，也不要放进 APK、用户下载包或公开镜像。

## 公开和分发前

本仓库不包含原发布密钥和密码，签名材料按[上文](#android-签名文件)放在仓库外。原 Android 包名和 Windows 数据目录保留用于兼容。自行发布时请检查包名、更新渠道、服务地址、联系方式和收款二维码。

项目自有代码的开源许可证尚待确定。第三方依赖、模拟器核心、字体、图片和音视频组件需分别核对许可及再分发条件，并保留相应声明。

## Windows 汽水游戏厅

运行 `.\win-cpp\build.cmd arcade E:\Soda`。旧入口 `gba` 仍有效。首次构建需要从 NuGet 获取固定版本并验证 SHA-256 的 WebView2 SDK，运行需要 WebView2 Runtime。C++23 宿主与大厅界面位于 `win-cpp/arcade`，封面、星轨汽水角色插画和目录来自安卓资源，资源由 RC 编入 EXE，独立核心无需跟随主程序重新打包。

用 `.\win-cpp\build.cmd arcade-test E:\Soda` 验证目录扫描、核心安装和内置 GBA 测试程序。另可执行 `汽水游戏厅.exe --check-ui` 逐页检查渲染并将八张预览保存在系统临时目录的 SodaArcade-check-进程号下。详见 [PC 游戏厅说明](win-cpp/RapidGBA.md)。
