# 应用图标


`lite.svg` 是汽水盒子的扁平锁扣匣，`rapid.svg` 是汽水GBA模拟器 的闪电掌机。两者均为 256 单位画板、56 单位圆角，保持四周透明。安卓将匣盖延伸至遮罩边缘，掌机用同色背景延展机身，外层形状由桌面决定。通知和主题图标使用简化的单色矢量轮廓。

仅在更改 SVG 时需要在 SodaBox 根目录运行以下命令。

```powershell
npm install --prefix win-cpp/build/icon-tools --no-audit --no-fund @resvg/resvg-js@2.6.2
node win-cpp/icons/build.cjs
```

生成器输出两份 Windows ICO，每份包含 16 至 256 像素共十档，预览 PNG 位于 `win-cpp/build/icon-tools`。检查小尺寸及圆形桌面遮罩，按项目发布流程构建四款软件。汽水盒子 Android 构建提取 lite.ico 中的 PNG。请同步更新安卓 GBA 图标资源。提交 SVG、ICO 及更新后的安卓资源。

构图工具来自 npm，普通构建无需安装。以下为 2.6.2 的 SHA-512 完整性记录。

- @resvg/resvg-js `xBaJish5OeGmniDj9cW5PRa/PtmuVU3ziqrbr5xJj901ZDN4TosrVaNZpEiLZAxdfnhAe7uQ7QFWfjPe9d9K2Q==`
- @resvg/resvg-js-win32-x64-msvc `ZXtYhtUr5SSaBrUDq7DiyjOFJqBVL/dOBN7N/qmi/pO0IgiWW/f/ue3nbvu9joWE5aAKDoIzy/CxsY0suwGosQ==`

汽水模拟器独立 Android 应用使用满版青色手柄图形。资源在 `Soda/app/src/main/res/drawable/soda_pad.xml`，随系统桌面自动裁切。
