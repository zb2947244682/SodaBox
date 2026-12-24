# Android GBA 维护

GBA 由 [RapidGBA](../android-gba/README.md) 独立构建。使用 `pwsh -File RapidGBA/build.ps1` 发布，游戏库默认目录为 /EGAME/GBA。游戏内「手柄映射」支持配置实体按键。NDS 的独立安装包不运行 GBA 游戏。

两个模拟器共用 RapidGBA 下的下载、目录迁移、接收面板、滤镜、按键宏、倒带及游戏工具界面。修改共享代码后检查两个安装包。参见 [NDS 验收](../android-nds/VERIFICATION.md) 和 [GBA 联机](../android-gba/relay/README.md)。
