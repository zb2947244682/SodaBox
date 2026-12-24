# Windows 原生版实现与协议

## 连接选择

`src/session.cpp` 在 UDP 9334 上使用 ASCII 探测串 `JDJYCAST-DISCOVER-V1`。应答是 UTF-8 JSON，包含 magic、port、name 和可选的 fc3 布尔值。端口值固定为 9333。地址取自 UDP 数据报来源。每张可用物理网卡向自身 IP、子网定向广播和全局广播发出三轮探测。接收页二维码内容为 `flashcast://<IPv4>`。

普通模式下，投屏端先对目标 IP 单播探测。对端声明 fc3 时优先连接 TCP 9333。未发现能力或 TCP 不可达时可使用原客户端支持的 UDP 控制。严格模式直接要求加密通道，接收端对明文控制返回 DENY。已建立的加密会话在重连时继续使用 TCP，重新交换临时密钥。

## 控制与会话

两种通道都用同一条控制消息。前四个字段以单个 ASCII 空格分隔，最后的设备名可以包含空格。

```text
FC2 <32个十六进制字符的会话ID> <递增序号> <命令或状态> <设备名>
```

命令为 PLAY、PAUSE、BYE。应答回显会话 ID 和序号。明文控制使用 UTF-8 数据报，加密控制使用下文的 TCP 记录。

| 应答 | 处理 |
|---|---|
| ASK | 等待本地确认，投屏端不采集、不发送媒体 |
| READY | 允许发送，等待接收端成功解码 |
| LIVE | 画面已解码，开始计入投屏状态 |
| WEAK | 上次成功解码距今超过 3 秒，投屏端请求关键帧 |
| PAUSED | 暂停发送音视频，保留会话 |
| BUSY | 另一会话正在使用接收端 |
| DENY | 拒绝、断开或不接受明文传输 |

心跳目标间隔 400 ms。连续失联 2 秒停止向对端发送媒体，30 秒后结束尝试。接收端 10 秒未收到有效心跳会释放会话。对端连续 12 秒以上停留在 READY 时投屏端报告首帧超时。播放时以定期关键帧帮助恢复丢失的参考帧。

## FC2 兼容媒体

按原工程的 `win-rust/src/protocol.rs` 与 `android/app/src/main/java/com/jdjy/flashcast/core/Protocol.kt` 实现。头字段为大端序。会话 ID 尾标是 32 个 ASCII 字符。

```text
FCS1 [类型 u8] [帧号 u32] [片序号 u16] [片数 u16] [数据] [会话 ID]
```

每片数据最多 1187 字节，帧号从 1 开始。类型 0 为 Annex-B 关键帧，1 为普通 H.264 帧。类型 4 为 48 kHz、16 位小端、双声道、交错 PCM，每包 240 个采样帧，共 960 字节。旧版类型 3 保活包不会送入解码器。新版的连接活性由控制心跳判断。

兼容包按源 IP 和会话 ID 筛选。该标记只能隔离会话，无法抵御窃听或伪造。接收端校验片序号、片数、帧类型和 PCM 大小。重组器只保留最近三个帧号，单帧最多 8192 片，已完成帧的迟到分片会被丢弃。

## FC3 原生媒体

`src/wire.cpp` 实现项目专用加密封装。它复用了 RTP 视频与音频载荷结构，并定义了自有扩展、加密和控制格式。不能作为标准 SRTP 或 WebRTC 端点使用。

1. TCP 建立后，双方各自生成临时 ECDH P-256 密钥对，交换一行 `FC3 <BCRYPT_ECCPUBLIC_BLOB 的十六进制表示>`，行尾用 LF。用 CNG BCryptSecretAgreement 和 SHA-256 哈希 KDF 派生 32 字节密钥，追加按字典序排列的两条握手文本。
2. 控制消息用 AES-256-GCM 加密，以密文和 16 字节标签的十六进制文本逐行发送。12 字节 nonce 的前 4 字节是方向或流编号，后 8 字节为递增包序号，均使用大端序。四个编号依次对应发送端控制、接收端控制、视频和音频。控制计数器在每次 TCP 连接时重置，音视频使用各自的计数器。
3. RTP 头置扩展位。H.264 的 PT 为 96，时钟 90 kHz，按单 NAL 或 FU-A 发送，最后一片置 Marker。Opus 的 PT 为 111，时钟 48 kHz，每包 10 ms 双声道，目标 128 kbps。视频和音频 SSRC 分别取会话 ID 的前 4 个和随后 4 个原始字节。
4. 扩展标识 0xFC03，长度 4 个 32 位字。扩展字段为帧号 u32、片序号 u16、片数 u16 和包序号 u64。RTP 序号是包序号的低 16 位。32 字节头部作为附加认证数据。密文后附 16 字节标签。
5. 只有控制流程已接受的源地址才能进入重组流程。完成认证后重建 Annex-B 或交给 Opus 解码。断开时清除分片、排队音视频、最近画面和会话状态。

该握手没有可信身份绑定。设备发现、密钥协商元数据和 RTP 头可见。不要把「仅限加密连接」当作身份白名单。

## 媒体和资源生命周期

- UI 线程持有 HWND、Direct2D 渲染目标和文字资源。显示线程读取最新图像的共享指针，不直接调用阻塞式编码或网络操作。
- 发送端的控制、画面和音频各有工作线程。DXGI 按 HMONITOR 查找输出，在对应适配器上创建设备。D3D11 执行双线性缩放，读回 BGRA 后由 libyuv 转为 NV12 或 I420。旋转屏幕、全部屏幕和桌面复制不可用时使用 GDI。
- 接收端通过 Winsock select 处理发现、控制和数据包。视频队列上限 8 帧，音频 16 包，满时移除最旧项。每次重新连接分配新的会话代数，旧解码线程产物不能覆盖新会话。
- Media Foundation 通过系统目录按需加载 mfplat.dll，调用同步 H.264 Transform。NV12 解码时区分有效显示区域和对齐后的平面高度。无法初始化或处理时回退到静态 OpenH264。预编译的着色器字节码直接嵌入程序。
- WASAPI 仅使用默认渲染端点。采集为共享模式回环，播放为共享模式输出，系统负责设备格式转换。Opus 使用低延迟模式，兼容会话直接发送 PCM。

## 实现参考

系统编解码器接口见 Microsoft 的 [H.264 编码器](https://learn.microsoft.com/en-us/windows/win32/medfound/h-264-video-encoder) 和 [H.264 解码器](https://learn.microsoft.com/en-us/windows/win32/medfound/h-264-video-decoder)。认证加密参数见 [CNG 认证模式结构](https://learn.microsoft.com/en-us/windows/win32/api/bcrypt/ns-bcrypt-bcrypt_authenticated_cipher_mode_info)。视频及音频 RTP 载荷分别参考 [RFC 6184](https://www.rfc-editor.org/rfc/rfc6184.html) 和 [RFC 7587](https://www.rfc-editor.org/rfc/rfc7587.html)。
