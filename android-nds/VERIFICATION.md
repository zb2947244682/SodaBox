# NDS 验证

Windows 运行 `pwsh -File Soda/pc/build.ps1 -NoPublish`，检查唯一 NDS 核心、键位、ZIP 往返和版本资源。使用 `win-cpp/build/SodaChecks.exe --record nds "游戏路径" 600` 验证录像及 ZIP 导出。

Android 在隔离设备上从 android 目录运行 `.\gradlew.bat :soda:installDebug :soda:installDebugAndroidTest`。将本地测试卡带复制至 com.jdjy.soda.debug 的 cache/test.nds，使用 AndroidJUnitRunner 运行 NdsStandaloneTest、NdsDeviceTest、NdsTransferTest、PcTransferTest、ReceiveSheetTest 和 NdsAudioTest。缺卡带时部分测试会跳过。用实体手柄另测插拔、组合键、摇杆、保存与重启，确认键盘不受影响。

发布时核对 APK 的入口 NdsActivity、签名及版本，检查无其他平台核心。PC 的 runtime.zip 只应含 melondsds_libretro.dll。

## 本次验证

Android 15 模拟器通过 17 项仪器测试。游戏原声录像测试在第 81 帧插入 280 毫秒延迟，音频时长 2496000 微秒，视频时长 2507355 微秒。Windows 用《牧场物语·精灵驿站》录制 600 帧并导出 ZIP。NDS 的实体手柄按键、断连与重连仍需实测。
