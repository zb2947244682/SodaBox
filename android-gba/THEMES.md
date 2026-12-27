# 汽水游戏厅 · Android 主题系统设计

## 已接入 APK 的第一版

手机和平板进入「我的 → 皮肤与语言」，选择后可以预览，点「完成」保存皮肤，取消或返回恢复先前皮肤。语言沿用独立设置。电视游戏库侧栏打开「皮肤」后直接选择。当前可选薄荷像素、银灰掌机、迪迦奥特曼，以及原有的莓果和海盐像素配色。

「深色模式」独立保存为 SYSTEM、LIGHT 或 DARK。跟随系统在各设备进程根据当前系统状态解析，浅色或深色为固定覆盖。切换皮肤不会覆盖此偏好，也不会修改游戏滤镜、遮罩或手柄设置。应用自绘开屏使用当前主题，系统启动画面和系统权限窗口由 Android 控制。

### 新增一套内置皮肤

1. 复制 [alloy 目录](app/src/main/assets/themes/alloy/) 到 app/src/main/assets/themes 下的新目录，修改 theme.json 的 id、title、order。稳定 ID 不能复用。启动时 ThemeCatalog 自动扫描，无需修改枚举或业务页面。原有 MINT、BERRY、OCEAN 继续有效。title 可在 MintText.tsv 中添加翻译。
2. 以 [实际清单](app/src/main/assets/themes/tiga/theme.json) 为准。schema 为 1。base 放日夜通用属性，variants 下可配 light、dark、phone、tablet、tv、portrait、landscape 和平台 ID。覆盖顺序是 base、日夜、设备、方向、平台、设备.方向、设备.日夜、平台.日夜。窗口宽度从 600dp 起采用 tablet 样式，电视标记优先。平台名称使用小写，如 nds.dark。
3. 调色使用 #RRGGBB。canvas、surface、raised、selected、text、muted、edge、accent、onPrimary、highlight、focus、danger 区分明暗。缺值使用对应明暗默认，公共颜色不要写进仅适合浅色的 base。游戏专用 shell、frame、trim、face、turbo、utility 独立。圆角 radius、描边 stroke、按压 depth、焦点 ring 和框宽 outset 用 dp。
4. font 选 pixel 或 system。finish 选 flat、metal、prism。新配色或现有材质组合只需清单。新增绘制语言需要扩展 [ThemePaint](app/src/main/java/theme/ThemePaint.kt) 和 [ThemeIcons](app/src/main/java/theme/ThemeIcons.kt)。wallpaper 使用同目录小写 WebP 文件名，建议最长边不超过 2048px。opacity 为内容页不透明百分比，anchor 为水平裁剪位置 0–100。开屏使用全亮版。缺图回退纯色。
5. [ThemeTest](app/src/androidTest/java/ThemeTest.kt) 检查旧 ID、跨进程快照、明暗对比、资源尺寸、错误值和覆盖顺序。发布前实际检查手机、平板、电视及不同核心，特别是焦点、按下、宽屏裁剪和双屏触摸。面向公众分发前应核实第三方角色等素材的使用授权。

## 设计蓝图与后续路线

以下保留原设计目标。下面的嵌套清单是未来扩展草案，不是当前加载器格式。在线下载、用户混搭、通用九宫格和主题商店尚未实现。[交互样机](ThemeLab.html) 为早期设计比较，第三套云雾方案在 APK 中由迪迦主题替代。

## 1. 设计决策

让用户选择一套完整皮肤，也能单独替换壁纸、游戏外壳和按键外观。游戏厅保留页面结构、可点击区域、无障碍语义、遥控器焦点顺序和游戏行为的控制权。皮肤提供颜色、字体、形状、材质、图片、状态和动效参数。每新增一种美术风格，应能用同一组组件渲染，不复制首页、游戏库和模拟器页面。

首批建议用三套差异大的风格检验接口。现有薄荷、莓果、海盐三个 ID 都保留为像素家族的不同配色。

| 部位 | 薄荷像素 | 银灰掌机 | 云雾柔彩 |
|---|---|---|---|
| 字体与图标 | 像素字、整数网格 | 系统黑体、工业线标 | 圆润字形、面形图标 |
| 按钮 | 硬边、下移一格 | 拉丝底、塑胶键帽、内凹高光 | 大圆角、柔和阴影 |
| 背景 | 分层色带或像素插画 | 可平铺细纹和局部光泽 | 渐变光斑与静态噪点 |
| 游戏屏框 | 阶梯边缘 | 九宫格橡胶内圈与倒角 | 柔和细边与投影 |
| 电视焦点 | 双线高亮角标 | 高反差环与指示灯 | 外环与底色变化 |

## 2. 现有代码和改造落点

以 9ca3740 为基线。扫描 app/src/main/java 下 Kotlin 文件，18 个文件有 148 处 Color(0x 字面量，包含默认值、游戏内容和遮罩，不能全部机械替换。

| 现状 | 改造 |
|---|---|
| ArcadeIdentity.kt 以 ArcadeSkin 枚举名保存选择，电视逐个循环 | 持久化稳定 ID，注册表枚举预览卡。MINT、BERRY、OCEAN 作为旧别名。保留语言和深浅色偏好 |
| ConsoleTheme.kt 已提供 CompositionLocal、GameColors、ZuiTheme | 作为单一注入点。旧 MintPalette、ControllerFont、GameColors 从同一份解析结果派生，逐步删除桥接 |
| MintUi.kt 的 mintFont、plate、mintClick 固定了字体、描边与按压位移 | 保留点击、长按、滚动取消与反馈，按组件角色交给外观绘制器 |
| GameSkin.kt 的 ConsoleShell 自算 lcdBounds，GameAppearance.kt、DiscControls.kt、DsGame.kt 分别画按键 | 由各核心布局输出最终屏幕矩形与按键命中区，统一绘制外壳和键帽 |
| ScreenOverlay.kt 已支持自定义遮罩、透明度、全屏和分屏 | 保留为用户独立设置，明确与主题边框的优先级 |
| TvLibrary.kt、MappingDialog.kt、ReceiveSheet.kt、MigrationDialog.kt 存在独立控件 | 统一焦点、选中、危险操作、按下和不可用样式，检查独立 Dialog 窗口 |
| 主进程、:nds、:disc、:screen 分别创建 UI。NDS 已显式传皮肤、语言、明暗 | 统一启动参数，避免依赖跨进程偏好缓存。串流只使用接收设备主题 |

## 3. 工程划分

建议先在 app/src/main/java/theme 下按职责分包，接口稳定后再考虑拆 Gradle 模块。

- model 存放不可变的 ThemeSpec、语义色、文字样式、背景层、按钮、图标、边框、按键和动效定义。不依赖模拟器核心。
- catalog 管理内置清单、旧 ID、版本和资源索引。v1 只载入内置清单，未来可接下载目录。
- resolve 输入 ThemeSelection、窗口信息、明暗、语言、平台和场景，返回完整的 ResolvedTheme。纯函数，可做 JVM 表格测试。
- compose 提供 LocalArcadeTheme、ThemeBackground、ThemeSurface、ThemeIcon、ThemeButton、FocusRing。传统 View 的录像播放器使用同一套解析值。
- play 提供 ShellPainter、BezelPainter、KeyPainter。只接收最终矩形、方向、按钮角色和按下状态，不接收 ROM、按键映射或核心实例。
- settings 负责预览、应用、撤销、按平台覆盖和恢复默认。预览用局部 CompositionLocal，不写正式偏好。

在页面层统一使用 button.primary、button.secondary、button.danger、card.game、chip.genre、nav.item、dialog.panel、input.search、control.face、control.turbo、control.shoulder、control.dpad 等稳定角色。禁止根据具体皮肤 ID 在业务页写分支。平台差异只传角色与能力，例如 NDS 有两块屏幕，PSP 有摇杆。

### 样式解析规则

1. 用当前窗口可用宽高、方向和电视标志推导设备档位。电视优先，再按窗口分级。语言和字体缩放独立参与布局。
2. 基础主题 → 所选家族 → 配色 → 明暗 → 设备 → 方向 → 场景 → 平台 → 用户指定的背景、边框或键帽。按字段合并，列表整体替换。省略继承，显式 off 关闭可选装饰，禁止覆盖安全边界。缺图只回退该部件。
3. 同一组件先判不可用，再取选中或普通底色，再叠加按下反馈。焦点环独立最后画，选中与焦点同时存在时两者都必须可辨。加载时保留组件尺寸。
4. 切换风格后保留当前路由、滚动位置、选中项、焦点、用户按键坐标、主画面缩放和偏移。字体变化用行内最大高度统一按钮高度。切换主题不重启核心、重建串流或改动存档。

### 一份清单示意

以下为局部覆盖示例。其余字段由内置 base 补足。每个资源名在同包资源表中解析，不能接受任意文件路径。

```json
{
  "schema": 1,
  "id": "soda.alloy.silver",
  "revision": 1,
  "base": "soda.base",
  "names": {"zh": "银灰掌机", "en": "Silver", "ja": "シルバー"},
  "assets": {
    "grain": "textures/grain.webp",
    "rim": "frames/rim.webp",
    "cap": "keys/cap.webp",
    "turbo": "keys/red.webp"
  },
  "typography": {"body": "system", "numeric": "mono"},
  "background": {"library": {"asset": "grain", "fit": "tile", "opacity": 0.12}},
  "components": {
    "button.primary": {
      "shape": {"radiusDp": 10},
      "normal": {"fill": "#FFB054", "text": "#18232D"},
      "pressed": {"offsetDp": 1, "shadow": "inset"},
      "focused": {"ringDp": 3}
    },
    "control.face": {"asset": "cap"},
    "control.turbo": {"asset": "turbo"}
  },
  "bezel": {"asset": "rim", "slicePx": [18,18,18,18], "outsetDp": 8},
  "variants": {
    "dark": {"colors": {"canvas": "#15181D"}},
    "tv": {"components": {"button.primary": {"focused": {"ringDp": 4}}}},
    "nds": {"bezel": {"outsetDp": 4}}
  }
}
```

九宫格切片顺序为左、上、右、下，单位为素材像素。边框外扩、组件尺寸用 dp，文字用 sp。圆角、阴影、纹理、九宫格和路径均由受控绘制器实现。清单不接受可执行代码、脚本、布局回调和网络 URL。

## 4. 游戏画面与设备

把当前布局计算结果封装为 PlayGeometry，包含窗口、可见屏幕列表、触摸变换、控制区和装饰安全区。预览与实机共用以下规则。

- 从背到前依次为全屏背景、掌机壳、游戏画面、用户滤镜与遮罩、外沿边框、触控键、菜单和焦点。滤镜实际仍由原渲染链处理。主题不能修改原始像素。用户选择 BEZEL 或自带外壳的全屏遮罩时，优先保留用户外壳，避免双框。
- 单屏默认沿用最大等比显示。取每侧可用留白与主题期望外扩的较小值。在贴边侧裁掉装饰，绝不为了边框缩小画面。用户可移动主画面，边框跟随。允许按键覆盖画面，皮肤只绘制，不挪动命中区。
- NDS 直接消费两块屏幕的最终矩形。上下、左右、主副、换屏时按可见区域画框。屏间距不足时内侧各占至多一半。触笔始终沿用原坐标变换。串流端只有合成画面时按解码布局提取可见区，信息不足仅画外框。
- A/B 共用普通键帽，连发 A/B 共用另一种键帽，仍显示 A/B。除颜色外增加双环等形状差异。按压只动视觉层，透明度、网格吸附、隐藏额外按钮和手柄映射不属于皮肤。
- 串流时只在接收端画主题，不能将手机外壳压进视频帧。游戏截图、原画录制与带壳分享使用不同合成出口。

| 场景 | 布局约束 |
|---|---|
| 手机及窄分屏 | 按当前窗口布局。背景铺到屏幕边缘，内容避让系统栏和刘海。横屏和竖屏允许不同构图与裁剪焦点 |
| 平板及宽窗口 | 以 600dp、840dp 为起始分级，结合字体和最小卡宽确定列数。3:2 封面不拉长，宽屏增加列数或侧栏，避免将整页锁在手机宽度 |
| 电视及电视模式 | 不靠宽度识别电视。菜单内容预留可配置安全区，背景与游戏画面仍可全屏。保留遥控器导航和默认关闭的手柄导航，焦点边框不被列表裁掉。屏边空间不足时隐藏标语与角标 |

## 5. 加载、性能和恢复

主进程独占写入选择。启动 NDS、DiscPlayer、接收串流时传小型快照，含 ID、资源版本、用户覆盖版本、明暗和语言。子进程从只读版本目录载入，进入前台时校验最新版本。保持在用包直到旧会话退出。预览失败、版本不兼容或解码失败时回退到内置薄荷，保留用户原选择供恢复。

优先用矢量、渐变、平铺小纹理和九宫格。大背景按窗口尺寸异步下采样，按资源版本、尺寸和明暗缓存。以 3840×2160 的四字节像素计算，一张全屏解码图约 31.6 MiB。电视背景优先用 1920×1080 加细纹层。静态层用 drawWithCache，游戏每帧只更新实际变化的按键。禁止在视频帧回调解析清单、读磁盘或创建整屏位图。内存紧张先丢预览和装饰，保留主画面与输入。

未来主题包走独立下载通道，主程序保留兜底主题。验证来源、资源摘要、格式、解压后体积、图片像素上限、路径越界和重复条目。先在临时目录完整验证，再原子切换，失败回到上一版。首期不需要改核心插件、后端或上传脚本。

## 6. 落地顺序和验收

1. 固定当前三套皮肤的截图基线，覆盖启动页、首页、发现、详情、游戏库、联机、设置、核心管理、传输、存档、映射、弹窗和串流。先迁移注册表、旧偏好、跨进程快照与颜色桥，保证原外观可回退。
2. 迁移按钮、卡片、导航、图标、字体、弹窗和背景。用银灰掌机验证非像素方案。更换主题只加清单和素材，业务页不用改。
3. 接入 GBA、NDS、通用核心和串流的画面外框与键帽。逐项验证横竖屏、双屏触摸、遮罩、用户拖动、透明度、全屏和录制。
4. 上线皮肤库，支持游戏库、游玩、弹窗三种场景预览，日夜切换、应用与撤销。后续再接远端主题包。

验收建议覆盖 Android 7 的低配设备、窄分屏、4:3 与 16:10 平板、16:9 电视，以及中英日和大字号。自动检查组合状态、资源缺失、旧配置、焦点回退与跨进程一致性。用相同 ROM 和滤镜对比切换前后输入命中、游戏帧耗时、串流解码和内存峰值。样机通过不代表 APK 已通过这些验收。
