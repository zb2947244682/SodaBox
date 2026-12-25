# SodaBox 项目交付规则

以下规则适用于整个仓库及其所有子目录。

## 每次修改都要完成交付

1. 修改前检查当前分支、工作区和远端状态，保留用户已有的改动。
2. 每次修改代码、资源、依赖或构建配置后，运行相关检查，并为所有受影响的应用重新打包。改动共享模块时，检查 Windows 和 Android 两端的依赖，不能只打包直接修改的目录。打包后又改了代码，必须重新打包。
3. 核对构建结果和最终输出文件。Windows 交付 Release EXE，Android 交付已签名并通过签名校验的 Release APK。仅修改说明文档或 AGENTS.md 时无需打包，仍须提交并推送。
4. 每次完成修改后，检查差异，只提交本次相关改动，执行 Git 提交并推送到当前工作分支对应的远端分支。确认远端已包含提交，不得只做本地提交。不得把签名密钥、密码、临时文件或无关改动纳入提交。
5. 交付时说明检查结果、产物路径、提交哈希和推送状态。构建、签名或推送失败时，先排查并重试。仍有阻塞时，明确说明原因和未完成项，不得将旧产物当作本次构建成果。

## 打包入口

在仓库根目录用 PowerShell 执行对应命令。默认统一输出到 `E:\Soda`。环境和签名要求见 [README.md](README.md)。

| 应用 | Windows | Android |
| --- | --- | --- |
| 汽水盒子 | `.\win-cpp\build.cmd core E:\Soda` | `.\android-core\build.ps1 -Variant Release` |
| 汽水 GBA 模拟器 | `.\win-cpp\build.cmd gba E:\Soda` | `.\android-gba\build.ps1 -Variant Release` |
| 汽水 NDS 模拟器 | `.\win-cpp\build.cmd nds E:\Soda` | `.\android-nds\build.ps1 -Variant Release` |

## Windows 构建约定

- 每次打包 EXE，包括增量构建，都必须通过共用构建流程强制结束当前目标在构建目录和指定输出目录中的所有运行实例，等待退出后再继续。无需等待用户手动关闭。按完整路径匹配，避免误关其他目录中的同名程序。权限不足时请求管理员授权，不能因文件占用而跳过打包或改到临时目录交付。强制结束会丢失未保存的内容。
- 构建脚本和文档示例中的一次性文件及目录一律使用 Windows 系统临时目录（`%TEMP%` 或 PowerShell 的 `$env:TEMP`）。使用唯一名称，成功或失败后都要清理。正式产物、可复用缓存及构建工具管理的中间产物按原有目录存放。
- `SodaArchive.dll` 和 `7-Zip-License.txt` 保留在 `win-cpp\build`，不复制到统一输出目录。
