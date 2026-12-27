# 应用图标

## 汽水游戏厅

两端共用[薄荷气泡手柄原图](../../android-arcade/app/src/main/res/drawable-nodpi/soda_pad.png)。Windows 构建通过 [icon.ps1](../arcade/icon.ps1) 生成十档 ICO，资源编号为 101。

安卓旧版桌面通过 `drawable/launcher.xml` 加载原图。Android 8 起使用 `drawable-v26/launcher.xml`，更换时同步检查背景 `night.xml`、前景 `handheld.xml` 和 `soda_layer.png`、单色图标 `rapid_mono.xml` 及电视横幅 `tv_banner.xml`。检查圆形裁切和小尺寸辨识度。

## 汽水盒子

两端盒子使用 `lite.svg` 生成的 `lite.ico`，安卓构建从中提取 PNG。旧工具也会生成 `rapid.ico`，当前游戏厅不使用它。

仅在更改 SVG 时需要在 SodaBox 根目录运行以下命令。

```powershell
npm install --prefix win-cpp/build/icon-tools --no-audit --no-fund @resvg/resvg-js@2.6.2
node win-cpp/icons/build.cjs
```

构图工具来自 npm，普通构建无需安装。以下为 2.6.2 的 SHA-512 完整性记录。

- @resvg/resvg-js `xBaJish5OeGmniDj9cW5PRa/PtmuVU3ziqrbr5xJj901ZDN4TosrVaNZpEiLZAxdfnhAe7uQ7QFWfjPe9d9K2Q==`
- @resvg/resvg-js-win32-x64-msvc `ZXtYhtUr5SSaBrUDq7DiyjOFJqBVL/dOBN7N/qmi/pO0IgiWW/f/ue3nbvu9joWE5aAKDoIzy/CxsY0suwGosQ==`
