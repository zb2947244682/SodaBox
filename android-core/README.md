# 汽水盒子 Android

在本目录运行 `.\build.ps1` 生成调试 APK，或运行 `.\build.ps1 -Variant Release` 签名发布。发布包以 `汽水盒子.apk` 输出到 `E:\Soda`，可用 `-OutputDir` 改写；未签名原包留在 `app/build/outputs/apk`。请保留完整仓库，环境和共享依赖见[项目首页](../README.md)。

游戏功能由[汽水NDS模拟器](../android-nds/README.md)提供。盒子不再加载模拟器核心。

独立应用包 `com.jdjy.litebox`。使用 Kotlin、Jetpack Compose、ZUI Compose 和内置的 WebRTC 库。首页进入各工具，投屏在打开时初始化。无需将手机与 Windows 版绑定。

## 使用

- **扫码接收数据** 接收 APK 与普通文件时共用汽水 GBA 模拟器风格的面板。APK 显示进度条、传输速度和校验结果，核对来源后点「安装」。远程协助的普通文件传输只提供已传输大小和速度，完成后显示文件名和字节数。盒子不接收游戏。

- **哔哩哔哩** 支持粘贴 B 站 App 复制的完整分享文案或接收系统分享的文本，粘贴、编辑、接收分享和登录后均不会自动解析。点击「解析」后提取 b23.tv、bili2233.cn 短链及视频链接。支持 BV、av、番剧、分 P、合集及 UP 主投稿分页。点右上角「账号登录」进入扫码登录。可直接扫码，也可点击「保存到相册」，从哔哩哔哩的「扫一扫」选择刚保存的 PNG，确认后回到汽水盒子点击「我已登录」。保存不会刷新二维码。二维码保存到相册的「汽水盒子」目录，无需申请旧版存储写入权限。请勿分享登录二维码，使用后建议删除。每次点击只查询一次扫码结果，切换应用时保留同一张二维码，不做定时查询。登录 Cookie 保存在应用的 CookieManager 中，非扫码期间返回前台会核对已保存的登录状态。平台的账号、可播放范围及访问频率限制依然生效。空间接口可能返回 HTTP 412。
- **下载** 点击「选集」可按标题或集数查找，点标题切换预览，勾选多集或对搜索结果全选、反选。未勾选时下载当前集。选择清晰度和编码或仅音频，底栏显示保存位置及当前集预计大小。点「保存到」更换或取消固定目录。批量下载前使用系统文件选择器固定目录，再点击下载。各集按选定规格匹配，底栏显示进度与实时速度，完成后可播放、打开固定目录或重试未完成的集数。请保持下载页打开，预留轨道和封装文件的临时空间。没有音轨的视频会保存为无声 MP4。Android MediaMuxer 生成 MP4，纯音频也是 MP4 容器，不转 MP3。只下载有权保存的内容。
- **远程协助** 使用「扫码连接电脑」或「使用连接码」查看电脑画面和声音，电脑按次授权后支持触控和文字输入。局域网文件传输使用独立的扫码入口，详见[协议说明](../win-cpp/remote/README.md)。
- **投屏器** 复用同仓库 FlashCast Android 的收发协议、媒体管线、前台服务及 ZUI 界面。按系统提示允许本地网络、录屏及所需音频权限。
- **令盾验证码** 单击账号复制当前验证码。长按可置顶、重命名、删除或更新 HOTP 计数，删除需再次确认。右上角「更多操作」可添加账号或导入与加密备份。支持 TOTP、HOTP、Steam，保留各账号设置的位数。迁移支持旧版 JSON 数组、令盾 JSON、Aegis 明文 JSON、otpauth 文本和加密 TSBK v1。密钥由 Android Keystore 中的 AES 密钥加密保护。卸载或清除数据前请导出加密备份并保管密码。

## 构建

安卓工具箱与NDS模拟器分别构建、签名与发布。签名材料默认在 `E:\FOL\signing\android`，文件构成与证书指纹见[项目首页](../README.md#android-签名文件)，可用 `-SigningDir` 改写。


```powershell
.\gradlew.bat :app:assembleDebug :app:assembleDebugAndroidTest
.\gradlew.bat :app:assembleRelease :app:lintRelease
```


当前测试手机在 ADB 覆盖安装时出现过清除应用数据的系统记录。更新前先导出令盾加密备份，并确认备份可用。不要在日用手机上自动执行 ADB 覆盖安装。Debug 使用独立包名 `com.jdjy.litebox.debug`，不注册桌面或系统分享入口。请在独立测试设备运行 `:app:connectedDebugAndroidTest`。盒子的[仪器测试](app/src/androidTest/java/com/jdjy/litebox)覆盖工具页、B 站分享与登录、文件传输。游戏测试属于模拟器模块，分别见 [GBA 验收](GBA.md)和 [NDS 验收](../android-nds/NDS.md)。

## 复用来源

- ZUI Compose 1.0.1 来自 FlashCast 的本地 Maven 包。投屏代码保留原包名以便与同仓库上游比对。
- 启动器和应用共用青绿色扁平锁扣匣图标。`generateSodaBoxIcons` 从 `win-cpp/src/lite.ico` 提取 256 像素 PNG，保留圆角方底。通知和主题图标使用单色匣子。
- 连接码会话使用 WebRTC Android 150.7871.10 和 OkHttp 4.12.0，版本见 [app/build.gradle.kts](app/build.gradle.kts)。手机端只接收远程电脑画面。

## 模块与启动入口

| 模块 | 负责内容 |
| --- | --- |
| `:app` | 盒子工具和远程协助。长按正式版图标可扫码接收 APK 并手动安装 |
| `:ndscore` | NDS 核心库 |
| `:soda` | NDS模拟器，复用游戏库和 NDS 核心 |

独立 GBA 使用 [RapidGBA](../android-gba/README.md) 自己的 Gradle 工程。检查桌面长按菜单时，请以正式 APK 启动 Activity 的 `android.app.shortcuts` 声明为准。盒子和NDS 版通过 [ReceiveEntry](ui/ReceiveEntry.kt) 转发各自支持的接收操作，使用独立的任务归属，避免启动器清空正在使用的主任务。

### 验证桌面快捷方式

在 Android 15 测试设备上安装三款正式包后，从本目录执行 `pwsh -File ./check-shortcuts.ps1 -Serial <设备序列号>`。脚本只读取系统 ShortcutService 的注册信息，核对五个入口的标签、图标、启用状态、操作和目标组件。不同 Android 版本的系统输出格式可能有差异。

扫码请求仅本次有效。更新应用后重新打开，或从最近任务恢复时，不会自动重复扫码。需要再次接收时，请重新点击「扫码接收数据」。

验证三款应用的桌面快捷方式和应用内「扫码接收数据」。检查扫码取消、未知码拒绝、相机授权、安装包校验和系统安装确认。盒子不接收游戏。

「关于」显示版本和制作日期。「下载最新版」按当前应用选择官网同名安装包，下载时显示进度和速度。首次采样后显示 KiB/s 或 MiB/s。下载完成后检查包名、签名和版本，再交给系统安装器。

## NDS模拟器

独立应用模块 `:soda` 只加载 NDS 游戏库。核心、存档、局域网和验证步骤见[汽水模拟器](../android-nds/README.md)。
