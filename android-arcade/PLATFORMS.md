# 汽水游戏厅的平台接入

安装包标识保持 com.jdjy.rapidgba，Gradle 工程仍在 android-arcade。下列路径相对 app/src/main/java。

| 位置 | 职责 |
| --- | --- |
| arcade/Platforms.kt | 平台注册、设备可用性、外部文件路由、平台选择和返回 |
| arcade/LocalShelf.kt | 本地目录授权、搜索、3:2 封面、导入冲突确认、最近游戏 |
| arcade/RootDirectory.kt | 共享存储授权、按注册平台创建目录和保留既有授权 |
| arcade/DiscPlatform.kt | Libretro 平台文件识别、流式导入和启动参数 |
| arcade/DiscPlayer.kt、DiscControls.kt | libretro 会话、状态、手柄和触控 |
| arcade/gba | 连接现有 GamePage，沿用 GBA 的下载、联机、扫码和存档逻辑 |
| arcade/nds | melonDS 适配、文件规则、运行进程和输入生命周期 |
| overlay | 单屏或多屏遮罩，接收实际视口，不推断核心分辨率 |

GBA 继续在主进程运行。NDS 使用私有的 :nds 进程。两个核心导出同名 JNI 工具函数，禁止在同一进程混用它们的句柄。播放器接收文件 URI 和启动时的显示设置。模拟会话负责打开核心、暂停输入、保存、关闭及释放。平台库只持有游戏元数据。全局设置由主进程写，NDS 的控制、滤镜及自动存档由播放器写。

NDS 原生库由 android-arcade/ndscore 生成，运行代码位于 arcade/nds/runtime。prepareNdsRuntime 只同步 android-core 的共享依赖。

## 增加平台

主包内置 GBA、NDS、PSP、PS2、NES、PSX、SFC 和共用前端。NDS 通过 ndscore 直接集成，五个内置 libretro 核心的资源和授权说明由 prepareBuiltinCores 合并。仅 PS3 由 plugins 模块的PS3 flavor 生成独立 APK。注册平台时同步维护主包 queries、插件 flavor、构建脚本及发布脚本的平台列表。CorePlugin 校验包名、签名与 CORE_API，按 ABI 和安装版本缓存只读库。升级插件时只递增对应平台 version.properties 的 code 并更新 name。NDS 使用 ndscore 的 JNI 库，其他插件的 assets/cores/<abi>/lib<name>.zip 包含同名 .so，来源与校验值在各自 assets/licenses/NOTICE.txt。

1. 在 arcade 下建立平台目录，定义稳定的小写 ID、游戏文件扩展名、核心及设备要求。支持本地文件时实现 LocalPlatform。需要专属库时实现 Platform。注册到 platforms 并添加相应的清单入口和测试。
2. 由适配器识别介质。多个平台可能都支持 ISO，应检查介质标识或让玩家选平台，不能只按列表顺序匹配。多轨光盘、固件和存储卡由各自的平台管理。不要把大镜像整体读进内存。
3. 引入独立核心模块，核对 ABI、最低系统版本、图形接口、授权和分发要求。核心依赖和共享源文件应计入发布指纹。新核心如需独立进程，在清单中明确指定并核对原生工具绑定。
4. 分别定义屏幕、触控、摇杆和按键映射。复用主题系统、封面和遮罩。只有实际实现过的联机、录像、金手指等能力才能在该平台展示。
5. 用平台和游戏身份隔离存档。即时档还需核对核心格式兼容性。覆盖前确认，写入失败需保留原文件。对目录授权、损坏文件、横竖屏、跨平台切换及退出落盘做回归测试。

## 手柄输入

游戏厅内的 GBA 和 NDS 共用 controller 目录。PadLayout 定义原机按键顺序及默认键码。Controller 负责设备识别、绑定关系、多输入合并、快捷操作边沿和帧序列。MappingDialog 负责设备切换、按键捕获及组合键编辑。平台接入时复用这些文件，不要复制各自的编辑器。

游戏输入与菜单操作需要不同的生命周期。游戏键按住时持续生效，存档类指令只处理按下沿，倍速还要接收释放沿。暂停、失焦、拔出手柄时清空输入。每次核心采样时合并组合键帧，再交给原有宏轨道。当前两个核心都使用低 12 位内的数字键。为 PSP、PS2 扩展模拟摇杆或压感键时，需要增加独立的模拟量通道，并同步扩展宏格式，不能将其塞入已有的数字键位。

Libretro 平台共享专用 :disc 进程，每次只运行一个核心。切换核心前释放会话。Play! 需要在 retro_init 前绑定 Android JavaVM，升级版本时验证 play_vm.c 使用的 Framework 接口和存档目录。前端版本来源、校验值和许可证见 app/src/main/assets/licenses/retro。

平台 ID 同时是按键配置和路径的稳定标识。注册平台后由根目录组件自动生成大写子目录。对共享后缀必须由用户决定平台。添加新系统还应配置 AndroidManifest 文件关联和相应的控制器布局，验证横竖屏、现有授权和共用格式路由。
