# 构建与发布

## 环境

在 Windows 11 x64 上安装 Visual Studio 或 Build Tools，选择使用 C++ 的桌面开发、MSVC x64、Windows 11 SDK 和适用于 Windows 的 CMake 工具。需要 CMake 3.25 以上、Ninja、Windows PowerShell，以及 VS Installer 提供的 vswhere。使用支持 C++23 的工具集。本次验证使用 VS 2026 Insiders、MSVC 19.52.37035、SDK 10.0.26100.0、CMake 4.3.1 和 Ninja 1.13.2。

文本编辑器首次构建从 NuGet 获取 WebView2 SDK 1.0.3537.50，从 npm 获取 markdown-it 14.1.1 和 KaTeX 0.16.28。CMake 校验 SHA-256，静态链接加载器，将脚本和许可信息嵌入 EXE。预览按需使用系统 WebView2 运行时。有 Node.js 时 CTest 会额外验证预览脚本。设置环境变量 LITEBOX_TEST_PREVIEW=1 可在窗口测试中实际启动 WebView2 检查公式渲染。

## 分别构建

**强制结束运行实例**　三个 Windows EXE 目标共用 CMake 的 `stop-product.ps1` 步骤。每次构建目标时，按完整路径匹配 build 下的原始 EXE 和 `SODA_OUTPUT_DIR` 下的中文名 EXE，强制结束所有匹配实例并等待退出。直接运行 CMake 或通过测试依赖构建这些目标时也会执行。其他目录的同名程序不受影响。请提前保存，脚本不会等待应用保存数据。权限不足时会请求管理员授权，拒绝授权或结束失败将中止构建。

Windows 汽水盒子每次通过 `build.cmd core` 打包（含增量打包）时，必须在构建成功并同步 EXE 和说明后，从指定输出目录启动 `汽水盒子.exe`，即使打包前未运行。启动需要管理员权限，拒绝授权或启动失败时打包命令报错。直接使用 CMake 打包请指定 `--target package_core`。仅编译 `SodaBox`、运行测试或打包模拟器不会自动启动盒子。

见[项目首页](../../README.md)。在本目录执行 `.\build.cmd core`、`.\build.cmd gba` 或 `.\build.cmd nds`，输出位于 build。链接完成后按 `SODA_OUTPUT_DIR`（默认 `E:\Soda`）复制一份到统一目录，构建目录原文件保留给测试脚本。脚本只构建选定目标及依赖，不执行安装或签名。

改写统一输出目录的两种方式：

- `.\build.cmd core E:\其他目录`，第二个参数会传给 CMake。
- `cmake -S . -B build -DSODA_OUTPUT_DIR=E:/其他目录`，之后照常 `cmake --build`。

该值写入 CMakeCache。改为其他路径后再执行不带参数的 `build.cmd` 不会自动复位，需要显式传回 `E:/Soda`。

## 依赖和交付

- SQLite 3.50.4 来自 [SQLite 官方 amalgamation](https://www.sqlite.org/2025/sqlite-amalgamation-3500400.zip)，原 ZIP SHA-256 为 `1D3049DD0F830A025A53105FC79FD2AB9431AEA99E137809D064D8EE8356B032`。third_party 下保留公共领域的 sqlite3.c 和 sqlite3.h。构建无需联网。禁用动态扩展加载，C 文件以 /O1 编译。
- 应用使用 /MT，C++23，Release /O2。app.rc 引入自制的多尺寸应用 ICO 和版本信息。操作图标在 src/icons.cpp 中以路径定义，随代码编入 EXE。输入法接口使用 IMM32。无需安装图标字体、下载素材或链接 COMDLG32、COMCTL32。app.manifest 提供 PerMonitorV2、长路径和系统兼容性声明。链接器生成并合并 UAC 声明。
- Windows 分发汽水盒子.exe、汽水GBA模拟器.exe 及各自同名的 .md 说明。`E:\Soda` 中的三个应用已按此布置，检查工具和托盘探针只留在 build，不复制。盒子目录还需包含 `SodaArchive.dll` 和 `7-Zip-License.txt`，用于加密压缩包支持及许可说明。两者只保留在 build，完整分发时需手动复制。运行时使用 Windows API、字体和 WIC 编解码器。远程协助页面与 Markdown 预览还需系统 WebView2 运行环境。此技术验证版没有签名或安装器。重新链接可能改变文件散列。
- 运行测试需要交互式 Windows 会话。隔离桌面、私有窗口站或系统托盘不可用时检查 CTest 的 Skipped 项。未在交互会话验证的构建不可宣称已覆盖这些场景。

### 下载与批量复制模块

- [Nayuki QR Code generator v1.8.0](https://github.com/nayuki/QR-Code-generator/tree/v1.8.0/cpp) 原始 C++ 文件静态编入，MIT 许可保留在源文件头。SHA-256 如下。
  - `third_party/qrcodegen.cpp` 为 `1F3B3FCDAC6954C32CF583CCD02EC9B5901F756A38C461ACEDC70BE4A77D3757`
  - `third_party/qrcodegen.hpp` 为 `B779C3B156CF7A57CE789D6FEE4FC991CCC2913774D26C909D22BB8F26B2A793`
- 使用系统 WinHTTP、Crypt32、Windows.Data.Json、Media Foundation 和 WMI 存储提供程序。需要带媒体组件的 Windows 11。构建和分发不依赖 Python、.NET 或 FFmpeg。
- 下载器使用 Windows 系统保存对话框，源目录选择使用 Windows 文件夹选择器。自动化测试不使用在线账号，不格式化设备，不请求关机。

### 令盾验证码

使用系统 BCrypt、Crypt32 和 Media Foundation，静态编入 [quirc](https://github.com/dlbeer/quirc/tree/92ebeb5430247769c13c7836e6855fd75b75c850/lib) 的二维码解码器。版本为提交 `92ebeb5430247769c13c7836e6855fd75b75c850`。保留 ISC 许可，以下为 third_party/quirc 下原始文件的 SHA-256，按上游 LF 换行计算。

- `decode.c` 为 `D4468C55ECD0D2F905A6813513708005E6D609EF0A3D32A17673313C7552A7C1`
- `identify.c` 为 `ADF6675F19DCCBAB1B247AF8C873CA5C4A9AD6FCD6E7085A1F1F41F5509C5822`
- `LICENSE` 为 `A70EF3EA032998EEAD2E2C7573A170A809EAE08E3CA134611F707EDA5932C8A9`
- `quirc_internal.h` 为 `75BFD30B544FC94F63FBC36AC968DB528B861586DAC9DC6D0250886935082272`
- `quirc.c` 为 `08BC9D3FF87C1A031B85B2F52F0847E54E92DF3DD53F7BC19A2C515116A8CE7B`
- `quirc.h` 为 `49660EA710ADD2D6F304A1323F53190F5A2BF34DB4DD160D633DB0C3F22BFBA5`
- `version_db.c` 为 `EE2655EB87C698B61C70111A7D69150ABB4C607907D5CBC9602CA918EAD03DF8`

### GBA 模拟器

[mGBA 0.10.5](https://github.com/mgba-emu/mgba/releases/tag/0.10.5) 的[上游源码包](https://codeload.github.com/mgba-emu/mgba/tar.gz/refs/tags/0.10.5) SHA-256 为 `91D6FBD32ABCBDF030D58D3F562DE25EBBC9D56040D513FF8E5C19BEE9DACF14`。仓库内 `third_party/mgba/core-0.10.5.tar.gz` 是未修改的源码子集，SHA-256 为 `AEADAF35E6160E9A2097030DD08D607A98C65201B287EB1210AED607B0A9B3D7`。

保留 include、ARM、core、GBA、util、GB 音频、Windows 内存与文件实现、ExportDirectory.cmake、blip_buf、inih 和 LICENSE。mGBA、blip_buf 和 inih 的许可文本也放在 third_party/mgba 下。配置阶段校验归档并解到构建目录，静态链接，无运行时解压。需替换或修改核心时，可修改构建目录 third_party/mgba/sources 中的源文件，再执行 `.\build.cmd` 重编译并重新链接。

### GBA 外壳素材

`src/gba-shell.png` 使用内置 image_gen 生成，作为资源嵌入。原始提示词如下。

> Create one production-ready transparent PNG asset, a wide landscape straight-on product photograph of a beautiful original early-2000s GBA-style horizontal handheld gaming console. Completely isolated on transparent background. Orthographic, exactly face on, perfectly level, centered, no perspective, no foreshortening, no tilt. Show the complete silhouette, all edges visible with small clear margins. Body about 2.35 times as wide as tall, curved grips, deep indigo-purple finely textured semi-translucent molded plastic, realistic seams and soft studio highlights, pale silver shoulder buttons just visible at the upper corners. Large centered totally flat plain solid black empty 3:2 screen occupying 53 percent of the console width with a thin graphite inset bezel. All screen edges must be absolutely straight horizontal and vertical. This is a functional emulator skin: image will be inserted onto this screen. No glare, no reflections and no artwork in the black display. Left: a single raised light grey plus-shaped D-pad, two small horizontal pill keys with tiny SELECT and START legends beneath the d-pad. Right: two glossy light gray round action buttons engraved B (lower left), A (upper right), tiny green LED, diagonal speaker slots below. Subtle branding "SodaBox" centered on the bottom bezel. High-end collector hardware, crisp realistic microdetail. No other branding, no hands, no cables, no shadows beyond the object, no other objects, no background. Wide composition.

### GBA 全屏场景

`src/gba-scene.png` 由内置 image_gen 以 `src/gba-shell.png` 为参考生成，SHA-256 为 `002A258C88B03D2C59DCBDE94F0557C5675EB61F5C1AEA2B3BB35B399A18F021`。掌机与周边在同一张 1672 × 941 图片中。图内屏幕范围为 (471, 222) 到 (1198, 648)，绘制时由模拟器实时填充。下方为完整提示词。

> Create a full bleed 16:9 landscape photorealistic retro gaming flat-lay. Image 1 is the reference for the exact single hero console. Rephotograph it as part of ONE cohesive, tangible, detailed scene in a collector's cozy gaming room, with natural occlusion, contact shadows, reflected color on translucent purple plastic and shared lighting. The reference SodaBox handheld lies FLAT in the center on a blue-green woven gaming desk mat printed with subtle pixel stars, clouds and tiny gold coins. Exactly overhead, perfectly level, no tilt no rotation. The handheld must be HUGE across almost the entire image width (92–95 percent) and occupy about 80 percent height. Preserve all its original button positions and labels, green power light, purple translucent body and silver buttons. This is an emulator bezel. The LCD is an absolutely rectangular pure solid black empty hole with SHARP square corners, perfectly horizontal and vertical, 3:2 ratio, BIG as possible, centered. No reflection, text, images or light on the black display at all. Arrange a collection of physical colorful translucent GBA cartridges with lovely tiny label artwork of fantasy landscape, racing, farm, pixel cat, a coiled link cable, a pair of silver AA batteries, a chunky enamel pixel heart pin and a little pixel star keychain, a hint of illustrated game manual pages along the top, bottom and corners. Some of these accessories are tucked under the console, other items cropped naturally by the picture boundary, all lit by the same warm sunlight from top left and soft cool cyan bounce fill on right. Like a nostalgic high-end gaming magazine cover photograph. Crisp realistic tactile details all over, with the hero console in sharpest focus. All objects obey same physical scale. No separate background layer, no collage, no floating icons, no second console, no borders or empty black margins, no added captions, no people, no franchise characters. Wide 16:9 full-bleed composition.

### 投屏器

依赖同仓库 [FlashCast Windows 1.2.0](../flash/upstream/PROTOCOL.md) 源码（本次验证版本 d17a61c）。请保留相邻的 `8.UtilityService/FlashCast/win`。构建需要 Windows SDK 中的 fxc。汽水盒子直接编译原项目的协议、会话、捕获、缩放着色器、音频和编解码模块，构建目录中的 base.cpp 将设置路径重定向到 LiteBox。未链接独立版 ZUI。投屏窗口和日志按需创建。投屏用到的 WS2_32、IPHLPAPI、d3d11 和 dxgi 直接导入采用延迟加载，其他 Windows 组件仍可能自行加载这些系统库。无需安装独立版投屏程序。

依赖版本、下载地址与 SHA-256 由[原项目依赖清单](../flash/upstream/deps.cmake)指定，包括 Opus 1.5.2、openh264-sys2 0.9.10 与 libyuv 3883727。配置时优先复制原项目 .cache 的源码压缩包到 build/flash/.cache，缺失时下载并校验。静态链接，运行时无需解包。见[第三方声明](../flash/upstream/THIRD_PARTY.txt)。


## Windows NDS模拟器

见[使用说明](../nds/README.md)。
