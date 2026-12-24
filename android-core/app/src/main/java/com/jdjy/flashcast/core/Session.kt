package com.jdjy.flashcast.core

import android.content.Context
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.projection.MediaProjection
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.PowerManager
import android.util.DisplayMetrics
import android.util.Log
import android.view.Surface
import android.view.WindowManager
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong

/** 实时统计数据，用于界面展示（与 PC 版 stats 字段对应） */
data class StreamStats(
    val width: Int = 0,
    val height: Int = 0,
    val fps: Int = 0,
    /** 瞬时码率，单位 bps。屏幕完全静止时编码器不产出，该值会归零 */
    val bitrate: Long = 0,
    /**
     * 本次投屏至今的平均码率，单位 bps。
     *
     * 硬件编码器在画面不变时**完全不输出**数据包，瞬时码率必然为 0。界面若直接
     * 显示瞬时值，静止画面下就会一直是"—"，看起来像故障。用平均值兜底，既能
     * 反映真实传输情况，也避免误导。
     */
    val averageBitrate: Long = 0,
    val codec: String = "H.264",
)

/**
 * 码率计算器：按累计字节数的增量换算瞬时码率，与 PC 版 RateCalculator 逻辑一致。
 */
class RateCalculator {
    private var lastBytes: Long = 0
    private var lastAt: Long = System.nanoTime()

    fun rate(totalBytes: Long): Long {
        val now = System.nanoTime()
        val elapsedSec = (now - lastAt) / 1_000_000_000.0
        if (elapsedSec <= 0) return 0
        val bps = ((totalBytes - lastBytes) * 8 / elapsedSec).toLong()
        lastBytes = totalBytes
        lastAt = now
        return maxOf(0, bps)
    }

    fun reset() {
        lastBytes = 0
        lastAt = System.nanoTime()
    }
}

/**
 * 把异常转换成可读文字。
 *
 * 很多异常（[android.os.NetworkOnMainThreadException]、[NullPointerException]、
 * [OutOfMemoryError] 等）的 message 为 null，直接拼 `${e.message}` 会让界面
 * 显示"无法连接到 X：null"，排查时毫无线索。这里保证总有可读内容。
 */
internal fun errorText(e: Throwable): String {
    val msg = e.message
    if (!msg.isNullOrBlank()) return msg
    return when (e) {
        is android.os.NetworkOnMainThreadException ->
            "主线程不允许建立网络连接"
        is java.net.SocketException ->
            "网络套接字异常（${e.javaClass.simpleName}）"
        is SecurityException ->
            "缺少权限（${e.javaClass.simpleName}）"
        else -> e.javaClass.simpleName.ifBlank { "未知错误" }
    }
}

/**
 * 投屏端会话：采集屏幕 → H.264 编码 → UDP 发送；可选音频。
 * 对应 PC 版 SenderSession。
 *
 * 屏幕采集依赖 [MediaProjection]，它必须在前台服务运行期间使用，否则会被系统回收。
 */
class SenderSession(
    private val context: Context,
    private val projection: MediaProjection,
    private val onState: (String) -> Unit,
    private val onStats: (StreamStats) -> Unit,
    private val onError: (String) -> Unit,
) {
    companion object {
        private const val TAG = "FlashCast.Sender"

        /** 静止画面下的保活间隔：远超接收端 5 秒的断连判定阈值 */
        private const val HEARTBEAT_INTERVAL_MS: Long = 1000L

        /**
         * 启动阶段的产出超时（毫秒）。超过此时长连**第一帧**都没出来，说明采集
         * 链路从一开始就没工作（典型：分辨率不被编码器接受、Surface 无效），
         * 必须报错，否则界面会永远停在"正在连接接收端"。
         */
        private const val STARTUP_TIMEOUT_MS: Long = 8000L

        /** 画面静止的告警间隔：仅打日志，不中断会话 */
        private const val IDLE_WARN_INTERVAL_MS: Long = 30_000L

        /**
         * 采集链路"假死"的判定阈值（毫秒）。
         *
         * 超过这么久**一点编码数据**都没有，就进入诊断流程。注意这只是"可疑"，
         * 不能直接认定故障：硬件编码器在画面完全静止时本来就不产数据。
         * 真正定性要靠 [isDisplayAlive]（虚拟显示是否还存在）。
         */
        private const val CAPTURE_STALL_TIMEOUT_MS: Long = 5000L
    }

    @Volatile private var encoder: VideoEncoder? = null
    @Volatile private var generation = 0
    @Volatile private var display: VirtualDisplay? = null

    /**
     * 采集与编码之间的取帧泵。
     *
     * 见 [SurfacePump] 的类注释：它保证屏幕静止时编码器仍有输入，
     * 否则接收端会因长时间收不到数据而误判投屏端已断开。
     */
    private var pump: SurfacePump? = null
    private var audioEncoder: AudioEncoder? = null
    private var target = ""
    val link = SendLink()
    @Volatile var adaptive = false
    @Volatile private var configuredRate = 0
    @Volatile private var effectiveRate = 0

    fun tune(res: CaptureResolution, fps: CaptureFrameRate, rate: CaptureBitrate, low: Boolean) {
        resizeHandler?.post {
            synchronized(this) {
                if (!active.get()) return@synchronized
                if (resolution == res && frameRate == fps && bitrate == rate && lowLatencyMode == low) return@synchronized
                resolution = res
                frameRate = fps
                bitrate = rate
                lowLatencyMode = low
                resizeCapture(sourceWidth, sourceHeight, true)
            }
        }
    }

    @Volatile private var videoSender: MediaSender? = null
    private var audioSender: MediaSender? = null
    private val active = AtomicBoolean(false)
    private val rate = RateCalculator()

    /** 本地编码启动看门狗，投屏状态由对方确认。 */
    private val streamingReported = AtomicBoolean(false)

    /** 上一次成功发出数据包的时间（毫秒），用于判断是否需要补心跳 */
    @Volatile
    private var lastPacketAt: Long = 0

    /** 会话开始时间（纳秒），用于计算平均码率 */
    @Volatile
    private var sessionStartedAt: Long = 0
    private var sampleAt = 0L
    private var sampleFrames = 0L

    /** 静止画面心跳线程：屏幕不动时编码器不产帧，需要主动发心跳保活 */
    private var heartbeat: Thread? = null

    private var stopped = false
    private var resizeThread: HandlerThread? = null
    private var resizeHandler: Handler? = null
    private val projectionCallback = object : MediaProjection.Callback() {
        override fun onStop() {
            if (active.get()) {
                onError("屏幕采集已被系统或用户停止")
                stop()
            }
        }

        override fun onCapturedContentResize(width: Int, height: Int) {
            scheduleResize(width, height)
        }
    }

    private val legacyListener = object : DisplayManager.DisplayListener {
        override fun onDisplayAdded(id: Int) = Unit
        override fun onDisplayRemoved(id: Int) = Unit
        override fun onDisplayChanged(id: Int) {
            if (id != android.view.Display.DEFAULT_DISPLAY) return
            val metrics = DisplayMetrics()
            @Suppress("DEPRECATION")
            context.getSystemService(DisplayManager::class.java).getDisplay(id)?.getRealMetrics(metrics)
            scheduleResize(metrics.widthPixels, metrics.heightPixels)
        }
    }

    // 回调与延时任务均在专用线程上，连续旋转只处理最终尺寸。
    private fun scheduleResize(width: Int, height: Int) {
        if (width <= 0 || height <= 0) return
        val handler = resizeHandler ?: return
        handler.removeCallbacksAndMessages(this)
        handler.postAtTime({
            resizeCapture(width, height)
        }, this, android.os.SystemClock.uptimeMillis() + 150)
    }

    @Synchronized
    private fun resizeCapture(width: Int, height: Int, force: Boolean = false) {
        if (!active.get()) return
        val current = display ?: return
        if (!force && sourceWidth == width && sourceHeight == height) return
        try {
            // MediaProjection 只授权一次。保留显示、网络和音频，仅替换视频输出。
            generation++
            current.setSurface(null)
            releaseVideo()
            sourceWidth = width
            sourceHeight = height
            codecFailed = false
            if (!startPipeline()) stop()
        } catch (e: Exception) {
            Log.e(TAG, "resize failed", e)
            onError("切换投屏方向失败，请重新投屏")
            stop()
        }
    }

    /**
     * 投屏期间的唤醒锁。
     *
     * 应用退到后台后，系统会认为"用户不再需要它"，逐步降低其调度优先级并允许
     * CPU 进入深度睡眠。编码器回调与 UDP 发送都依赖进程被真实调度，CPU 一睡，
     * 两者同时停摆，接收端就表现为"画面卡死"。持有 PARTIAL_WAKE_LOCK 让 CPU
     * 保持运行（屏幕仍可关），这是所有录屏/推流类应用的标准做法。
     */
    private var wakeLock: PowerManager.WakeLock? = null

    /**
     * 编码器报告致命错误时置位。
     *
     * 编码器的 onError 回调运行在编码器线程上，不能在那里直接 stop 自己
     * （MediaCodec 会抛 IllegalStateException）。因此回调只置位，由心跳线程
     * 串行执行收尾。
     */
    @Volatile
    private var codecFailed: Boolean = false

    /** 重建时需要的参数，由 startCapture 记录 */
    @Volatile
    private var lowLatencyMode: Boolean = true

    private var resolution = CaptureResolution.DEFAULT
    private var sourceWidth = 0
    private var sourceHeight = 0

    @Volatile
    private var frameRate: CaptureFrameRate = CaptureFrameRate.DEFAULT

    @Volatile
    private var bitrate: CaptureBitrate = CaptureBitrate.DEFAULT

    /** 实际采集尺寸。按屏幕比例换算得出，可能比预设更宽/更高 */
    @Volatile
    private var captureWidth: Int = 0

    @Volatile
    private var captureHeight: Int = 0

    /**
     * 第一步：建立 UDP 发送通道。
     *
     * 创建 socket 与 [java.net.DatagramSocket.connect] 都属于网络操作，Android 在主线程
     * 执行时会抛出 [android.os.NetworkOnMainThreadException]——而该异常的 message 恒为
     * null，界面上只会显示"无法连接到 X：null"，把真正原因彻底掩盖。因此这一步必须
     * 在后台线程调用（见 CastViewModel.beginCast）。
     *
     * @param withAudio 为 true 时一并建立音频通道（失败仅影响声音，不影响画面）
     */
    @Synchronized
    fun prepare(host: String, local: LocalAddress?, withAudio: Boolean): Boolean {
        if (stopped) return false
        return try {
            target = host
            videoSender = MediaSender(host, Ports.VIDEO, localAddress = local?.inetAddress, link = link)
            if (withAudio) {
                // 音频端口建立失败只降级为"无声音"，不应阻断整个投屏
                audioSender = runCatching {
                    MediaSender(host, Ports.AUDIO, localAddress = local?.inetAddress, link = link)
                }.getOrNull()
            }
            true
        } catch (e: Exception) {
            Log.w(TAG, "prepare transport to $host failed", e)
            onError("无法连接到 $host：${errorText(e)}")
            stop()
            false
        }
    }

    /**
     * 第二步：启动采集与编码。
     *
     * 调用前需先执行 [prepare] 建立发送通道。
     */
    @Synchronized
    fun startCapture(
        resolution: CaptureResolution,
        frameRate: CaptureFrameRate,
        bitrate: CaptureBitrate,
        lowLatency: Boolean,
        withAudio: Boolean,
        useMic: Boolean,
    ): Boolean {
        this.resolution = resolution
        this.frameRate = frameRate
        this.bitrate = bitrate
        if (videoSender == null) {
            onError("发送通道未就绪")
            return false
        }
        lowLatencyMode = lowLatency

        // Android 14+ 硬性要求：同一个 MediaProjection 实例必须先注册回调，
        // 才允许 createVirtualDisplay，否则抛
        // IllegalStateException: Must register a callback before starting capture。
        // 注册动作放在会话内部，保证"注册"与"采集"绑定在同一个对象上，
        // 不依赖外部（服务/界面）是否已经注册过。
        val worker = HandlerThread("cast-resize").apply { start() }
        resizeThread = worker
        val handler = Handler(worker.looper)
        resizeHandler = handler
        projection.registerCallback(projectionCallback, handler)
        if (Build.VERSION.SDK_INT < 34) {
            context.getSystemService(DisplayManager::class.java).registerDisplayListener(legacyListener, handler)
        }

        // 按手机真实屏幕比例换算采集尺寸。
        // 预设都是 16:9 横屏，而手机多为竖屏（如 1272×2772）。直接照搬会把
        // 画面压扁并填满黑边，接收端看到的就是"大片黑屏"。
        val metrics = DisplayMetrics()
        @Suppress("DEPRECATION")
        (context.getSystemService(Context.WINDOW_SERVICE) as WindowManager)
            .defaultDisplay.getRealMetrics(metrics)
        sourceWidth = metrics.widthPixels
        sourceHeight = metrics.heightPixels

        rate.reset()
        sessionStartedAt = System.nanoTime()
        sampleAt = sessionStartedAt
        sampleFrames = 0L
        active.set(true)
        lastPacketAt = System.currentTimeMillis()
        streamingReported.set(false)
        onState("connecting")
        link.run(target, { active.get() },
            { onState(if (it) "streaming" else "connecting") },
            { encoder?.requestKeyframe(true) },
            { onError(it); stop() })
        if (!startPipeline()) {
            stop()
            return false
        }

        if (withAudio) {
            if (audioSender == null) onError("声音发送通道不可用，已仅投画面")
            val aSender = audioSender
            if (aSender != null) {
                val audio = AudioEncoder(
                    onPacket = { bytes -> aSender.sendFrame(bytes, keyframe = true, type = Protocol.TYPE_PCM) },
                    onError = { message -> if (active.get()) onError(message) },
                )
                // 系统声音与麦克风是互斥的采集源：useMic=false 时采集系统内部播放声
                if (audio.start(mic = useMic, projection = projection)) {
                    audioEncoder = audio
                } else {
                    // 采集失败：关掉音频通道，仅保留画面
                    aSender.close()
                    audioSender = null
                }
            }
        }

        acquireWakeLock()
        startHeartbeat()
        return true
    }

    /**
     * 建立「编码器 + VirtualDisplay」这一段采集链路。
     *
     * 单独抽出来是为了支持**原地重建**：当链路因系统回收 buffer 队列而假死
     * （SurfaceFlinger 报 `dequeueBuffer ... -19`）时，只有这一小段需要重来，
     * UDP 通道、音频、心跳线程都可以继续用。
     */
    private fun tryEncoder(plan: VideoPlan, sender: MediaSender): VideoEncoder? {
        val pipelineId = generation
        val enc = VideoEncoder(
            encoderName = plan.codec,
            width = plan.width,
            height = plan.height,
            fps = plan.fps,
            bitrate = plan.bps,
            lowLatency = lowLatencyMode,
            onPacket = { data, keyframe ->
                if (active.get() && generation == pipelineId) {
                    sender.sendFrame(data, keyframe)
                    lastPacketAt = System.currentTimeMillis()
                    streamingReported.set(true)
                }
            },
            onError = { message ->
                if (active.get() && generation == pipelineId) {
                    Log.w(TAG, "encoder error: $message")
                    // 编码器挂了：标记待重建，由心跳线程统一处理（避免在回调线程里重入）
                    codecFailed = true
                }
            },
        )
        return if (enc.start()) enc else null
    }

    private fun startPipeline(): Boolean {
        val sender = videoSender ?: return false
        val plans = VideoCapabilities.plans(resolution, sourceWidth, sourceHeight, frameRate, bitrate)
        val (plan, enc) = plans.firstNotNullOfOrNull { option ->
            generation++
            codecFailed = false
            configuredRate = option.bps
            effectiveRate = configuredRate
            tryEncoder(option, sender)?.let { option to it }
        } ?: run {
            onError("视频编码器启动失败")
            return false
        }
        val pipelineId = generation
        val encWidth = plan.width
        val encHeight = plan.height
        captureWidth = encWidth
        captureHeight = encHeight
        encoder = enc
        Log.i(TAG, "capture plan $plan")
        if (plan != plans.first() || plan.fps < frameRate.fps || plan.bps < bitrate.bps ||
            minOf(encWidth, encHeight) + 15 < minOf(resolution.shortSide, sourceWidth, sourceHeight)
        ) {
            onError("已适配设备能力：$encWidth × $encHeight · ${plan.fps} 帧 · ${plan.bps / 1_000_000.0} Mbps")
        }

        // 通过 VirtualDisplay 把屏幕内容送到编码器。
        //
        // 中间插入 SurfacePump：VirtualDisplay → SurfaceTexture →(GL)→ encoder。
        // 这样即便系统因画面静止而不再提交新帧，泵也会按固定节奏重发上一帧，
        // 编码器因此始终有输入、始终有输出，接收端不会误判断开。
        // 详见 SurfacePump 的类注释。
        val encoderSurface = enc.inputSurface
        if (encoderSurface == null) {
            onError("编码器输入不可用")
            return false
        }
        val pump = SurfacePump(encoderSurface, encWidth, encHeight, plan.fps)
        // 泵发现编码器 Surface 失效（系统回收了 MediaCodec）时上报。
        // 回调运行在 GL 线程，不能在那里直接 stop 自己，故只置标记。
        pump.onSurfaceLost = {
            if (generation == pipelineId) {
                codecFailed = true
                lastPacketAt = System.currentTimeMillis()
            }
        }
        if (!pump.start()) {
            Log.e(TAG, "start surface pump failed")
            onError("画面中转层启动失败")
            pump.stop()
            return false
        }
        val pumpSurface = pump.displaySurface
        if (pumpSurface == null) {
            onError("画面中转层不可用")
            pump.stop()
            return false
        }
        this.pump = pump

        // createVirtualDisplay 在多种情况下会抛异常（回调未注册、投影已失效、
        // 分辨率不被支持等）。这些都属于"用户可见的启动失败"，不能让异常
        // 冒到主线程把应用打崩。
        val existing = display
        if (existing != null) {
            existing.resize(encWidth, encHeight, getScreenDensityDpi())
            existing.setSurface(pumpSurface)
            return true
        }
        display = try {
            projection.createVirtualDisplay(
                "投屏器",
                encWidth,
                encHeight,
                getScreenDensityDpi(),
                DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,
                pumpSurface,
                null,
                null,
            )
        } catch (e: Exception) {
            Log.e(TAG, "createVirtualDisplay failed", e)
            onError("屏幕采集启动失败：${errorText(e)}")
            return false
        }
        if (display == null) {
            onError("屏幕采集启动失败")
            return false
        }
        return true
    }

    /**
     * 释放「编码器 + 中转层 + VirtualDisplay」，保留 UDP 通道与心跳。
     *
     * 顺序很重要：先解绑 VirtualDisplay（停止往 Surface 送帧），再停中转层，
     * 最后释放编码器（Surface 的持有者）。反过来会让 VirtualDisplay 继续向
     * 已释放的 Surface 送帧，SurfaceFlinger 每帧报一次 ENODEV，白耗 CPU 与电量。
     */
    private fun releasePipeline() {
        display?.let { d ->
            runCatching { d.setSurface(null) }
            runCatching { d.release() }
        }
        display = null
        releaseVideo()
    }

    private fun releaseVideo() {
        pump?.stop()
        pump = null
        encoder?.stop()
        encoder = null
    }

    /**
     * 静止画面保活 + 链路看门狗。
     *
     * ## 保活
     *
     * H.264 编码器在画面不变时会**完全不输出**数据包（实测：屏幕静止超过 5 秒，
     * 一串 72 字节的 P 帧之后彻底静默）。接收端若用"多久没收到数据"判断断连，
     * 就会在用户没动屏幕时误判为投屏结束。因此定期发一个**只含协议头的空控制
     * 包**——它不参与解码，只用于向接收端证明"投屏端还活着"。
     *
     * 注意这里**不再每次心跳都请求关键帧**。最关键的原因在实测日志里：
     * 每次请求关键帧都会让 MTK 编码器内部重配编码会话，而 Android 的后台策略
     * 会在应用失去焦点后回收 MediaCodec——一旦 `MediaCodec.release` 发生，
     * `GraphicBufferSource` 立即 `disconnect`，队列进入 abandoned，
     * SurfaceFlinger 从此每帧报 `dequeueBuffer ... -19`(ENODEV)，编码器再也
     * 取不到像素。所以关键帧请求必须低频（见 VideoEncoder 的 3 秒节流）。
     *
     * ## 看门狗
     *
     * 链路一旦断开就**永远不会自己恢复**，因此必须能检测并原地重建。
     * 主判据是 [isDisplayAlive]：虚拟显示被系统回收后，
     * `VirtualDisplay.getDisplay()` 会返回 null，这是确定性信号。
     *
     * 早期版本用"多久没有编码输出"当判据，结果把"画面真的静止"（硬件编码器
     * 不产数据）误判为故障并转入静默态，导致真正故障时一次重建都没触发。
     */
    private fun startHeartbeat() {
        if (heartbeat != null) return
        heartbeat = Thread({
            var firstFrameAt = 0L
            var lastLogAt = 0L
            while (active.get()) {
                try {
                    Thread.sleep(HEARTBEAT_INTERVAL_MS)
                } catch (_: InterruptedException) {
                    break
                }
                if (!active.get()) break

                val now = System.currentTimeMillis()
                val silentMs = now - lastPacketAt

                if (!streamingReported.get()) {
                    // 还没出过第一帧：这是真正的故障窗口，超过阈值就报错
                    if (firstFrameAt == 0L) firstFrameAt = now
                    if (now - firstFrameAt >= STARTUP_TIMEOUT_MS) {
                        Log.e(TAG, "no first frame within ${STARTUP_TIMEOUT_MS}ms, aborting")
                        onError("屏幕采集未能启动（编码器无输出），请重新投屏")
                        stop()
                        break
                    }
                    continue
                }

                // ---- 编码器报告致命错误：收尾 ----
                if (codecFailed) {
                    codecFailed = false
                    onCaptureLost()
                    break
                }

                // ---- 链路看门狗 ----
                // 唯一可靠判据：虚拟显示被销毁。
                //
                // 注意**不能**用"多久没有帧/没有输出"来判断故障：实测本机
                // （OPPO ColorOS / Android 17 / MTK c2.mtk.avc.encoder）在屏幕
                // 静止时 inputFps 会降到 1，甚至整秒为 0，编码器完全不产数据。
                // 早期版本用 4 秒阈值判"链路已死"，结果用户只是没动手机就被
                // 误判，触发重建；而 MediaProjection 禁止重复创建 VirtualDisplay
                // （SecurityException），一次误判就会让整个投屏中断。
                if (!isDisplayAlive()) {
                    Log.w(TAG, "virtual display is gone, capture link is dead")
                    onCaptureLost()
                    break
                }

                // 仅记录：长时间无编码输出属于"画面静止"的正常表现
                val e = encoder
                val desired = if (adaptive && link.weak) configuredRate * 2 / 3 else configuredRate
                if (desired != effectiveRate && e != null) {
                    e.changeBitrate(desired)
                    effectiveRate = desired
                }
                val sinceOutput = if (e != null) now - e.lastOutputAt else Long.MAX_VALUE
                if (sinceOutput >= CAPTURE_STALL_TIMEOUT_MS && now - lastLogAt >= IDLE_WARN_INTERVAL_MS) {
                    Log.i(TAG, "no encoded output for ${sinceOutput}ms (screen static, link alive)")
                    lastLogAt = now
                }

                if (silentMs >= IDLE_WARN_INTERVAL_MS && now - lastLogAt >= IDLE_WARN_INTERVAL_MS) {
                    // 长时间无新像素：MTK 硬件编码器在画面完全静止时的正常表现，
                    // 不是故障，只记录日志便于排查，不中断会话。
                    Log.i(TAG, "screen idle for ${silentMs}ms, encoder silent (link kept alive by heartbeat)")
                    lastLogAt = now
                }
                if (silentMs >= HEARTBEAT_INTERVAL_MS) {
                    // 空载荷控制帧：只含协议头，接收端按"收到数据报"刷新活跃时间。
                    // 走视频端口与画面同通道，避免音频未开启时无处发送。
                    // 注意不能刷新 lastPacketAt，否则"编码器彻底无输出"就再也检测不到。
                    videoSender?.sendFrame(ByteArray(0), keyframe = false, type = Protocol.TYPE_CONTROL)
                }
            }
        }, "cast-heartbeat").apply {
            isDaemon = true
            start()
        }
    }

    /**
     * 采集链路已被系统回收（虚拟显示消失）时的处理。
     *
     * 这里**不能**尝试原地重建：Android 明确规定同一个 [MediaProjection] 实例
     * 只能调用一次 `createVirtualDisplay`，重复调用会抛
     *
     * ```
     * SecurityException: Don't take multiple captures by invoking
     * MediaProjection#createVirtualDisplay multiple times on the same instance.
     * ```
     *
     * （实测见本机日志。早期版本在这里做"重建"，结果不但没恢复，还把原本
     * 还在工作的会话直接打断，用户看到的现象就是"投屏几秒后自己退出"。）
     *
     * 正确做法是停止会话并明确告知用户需要重新授权——这也符合 Android 15+
     * 的设计意图：屏幕采集授权是一次性的，系统回收后必须由用户重新确认。
     */
    private fun onCaptureLost() {
        if (!active.get()) return
        Log.e(TAG, "capture pipeline lost, stopping session (needs re-authorization)")
        onError("屏幕采集已被系统回收，请重新点击投屏授权")
        stop()
    }

    /**
     * 虚拟显示是否仍然存活。
     *
     * 这是判定采集链路是否可用的**唯一可靠信号**，实测依据：
     *
     * - 链路正常时，`DisplayManager.getDisplays()` 里能看到我们创建的
     *   "FlashCast" 虚拟显示，且 [VirtualDisplay.getDisplay()] 返回非 null；
     * - 一旦系统回收了编码器（`MediaCodec release` → `GraphicBufferSource
     *   disconnect` → 队列 abandoned），这条虚拟显示会从 DisplayManager 中
     *   被移除，此时 `getDisplay()` 返回 **null**，且 `displayId` 变成
     *   INVALID_DISPLAY。
     *
     * 之前用"多久没有编码输出"来判断，无法区分"画面静止"和"链路已死"，
     * 导致故障时误入静默态、一次重建都没触发。改用本方法后判定是确定的。
     */
    private fun isDisplayAlive(): Boolean {
        val d = display ?: return false
        return try {
            d.display != null
        } catch (_: Exception) {
            false
        }
    }

    /** 取得唤醒锁，保证后台投屏时进程仍被正常调度 */
    private fun acquireWakeLock() {
        if (wakeLock?.isHeld == true) return
        try {
            val pm = context.getSystemService(Context.POWER_SERVICE) as PowerManager
            val lock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "FlashCast:cast")
            lock.setReferenceCounted(false)
            lock.acquire()
            wakeLock = lock
            Log.i(TAG, "wake lock acquired")
        } catch (e: Exception) {
            // 拿不到唤醒锁不影响前台投屏，只记录
            Log.w(TAG, "acquire wake lock failed: ${e.javaClass.simpleName}")
        }
    }

    /** 释放唤醒锁。必须与 [acquireWakeLock] 成对，否则会持续耗电 */
    private fun releaseWakeLock() {
        try {
            wakeLock?.let { if (it.isHeld) it.release() }
        } catch (_: Exception) {
        }
        wakeLock = null
    }

    /** 取屏幕的密度，用于 VirtualDisplay，使采集画面与真实屏幕比例一致 */
    private fun getScreenDensityDpi(): Int {
        return try {
            val wm = context.getSystemService(Context.WINDOW_SERVICE) as WindowManager
            val metrics = DisplayMetrics()
            @Suppress("DEPRECATION")
            wm.defaultDisplay.getRealMetrics(metrics)
            metrics.densityDpi
        } catch (_: Exception) {
            DisplayMetrics.DENSITY_DEFAULT
        }
    }

    /** 请求一个关键帧（接收端长时间未出画面时调用） */
    fun requestKeyframe() {
        encoder?.requestKeyframe()
    }

    /** 停止投屏并释放所有资源 */
    @Synchronized
    fun stop() {
        if (stopped) return
        stopped = true
        active.set(false)
        generation++
        resizeThread?.let {
            projection.unregisterCallback(projectionCallback)
            if (Build.VERSION.SDK_INT < 34) {
                context.getSystemService(DisplayManager::class.java).unregisterDisplayListener(legacyListener)
            }
            resizeHandler?.removeCallbacksAndMessages(null)
            it.quitSafely()
        }
        resizeHandler = null
        resizeThread = null
        heartbeat?.interrupt()
        heartbeat = null
        releasePipeline()
        audioEncoder?.stop()
        audioEncoder = null
        videoSender?.close()
        videoSender = null
        audioSender?.close()
        audioSender = null
        releaseWakeLock()
        runCatching { projection.stop() }
        onState("idle")
    }

    /** 刷新统计信息，由界面定时调用 */
    fun reportStats(): StreamStats {
        val bytes = videoSender?.bytesSent?.get() ?: 0
        // 平均码率：从会话开始累计。静止画面下瞬时值会归零，平均值仍能反映
        // "这条链路曾经真实传过多少数据"，避免界面一直显示"—"。
        val elapsedSec = (System.nanoTime() - sessionStartedAt) / 1_000_000_000.0
        val average = if (elapsedSec > 0.5) (bytes * 8 / elapsedSec).toLong() else 0L
        val now = System.nanoTime()
        val frames = videoSender?.framesSent?.get() ?: 0L
        val actualFps = ((frames - sampleFrames) * 1e9 / maxOf(1L, now - sampleAt) + 0.5).toInt()
        sampleAt = now
        sampleFrames = frames
        val stats = StreamStats(
            // 用真实采集尺寸，而不是预设值：两者在竖屏手机上并不相同
            width = captureWidth,
            height = captureHeight,
            fps = maxOf(0, actualFps),
            bitrate = rate.rate(bytes),
            averageBitrate = maxOf(0, average),
            codec = "H.264",
        )
        onStats(stats)
        return stats
    }

    val isActive: Boolean
        get() = active.get()
}

/**
 * 接收端会话：UDP 收包 → 解码 → 渲染到 Surface；可选音频播放。
 * 对应 PC 版 ReceiverSession，包含"投屏端断开约 5 秒后回到等待态"的行为。
 */
class ReceiverSession(
    private val onAudioError: (String) -> Unit = {},
    private val onState: (String) -> Unit,
    private val onStats: (StreamStats) -> Unit,
    private val onError: (String) -> Unit,
) {
    companion object {
        private const val TAG = "FlashCast.Receiver"
        /** 投屏端断开的超时判定（秒），与 PC 版 RECV_TIMEOUT_SEC 一致 */
        const val TIMEOUT_SEC: Int = 5
    }

    private var videoReceiver: MediaReceiver? = null
    private var audioReceiver: MediaReceiver? = null
    private var decoder: VideoDecoder? = null
    private var player: AudioPlayer? = null
    private val active = AtomicBoolean(false)
    private val rate = RateCalculator()

    /** 曾收到过画面（区别于"从未连接"的纯侦听） */
    @Volatile
    private var connected = false

    @Volatile
    private var lastFrameAt: Long = 0
    @Volatile private var videoPeer: java.net.InetAddress? = null

    /** 首个画面帧到达时的回调（运行在接收线程，界面层需自行切回主线程） */
    @Volatile
    var onFirstFrame: (() -> Unit)? = null

    private var statFrames: Long = 0
    private var statAt: Long = 0
    private var fps: Int = 0

    /** 当前是否正在接收画面 */
    val isConnected: Boolean
        get() = active.get() && connected

    val isActive: Boolean
        get() = active.get()

    /**
     * 启动接收。
     *
     * @param surface 渲染目标，由界面层的 SurfaceView 提供，必须有效
     * @param local 绑定的本机地址；为空时无法启动
     */
    fun start(surface: Surface, local: LocalAddress?, muted: Boolean = false): Boolean {
        stop()
        if (!surface.isValid) {
            onError("显示表面尚未就绪，请稍后重试")
            return false
        }
        val address = local?.inetAddress ?: run {
            onError("未检测到可用的局域网地址")
            return false
        }

        // 视频解码器直接输出到 Surface（零拷贝）。解码器的创建与喂帧都在接收线程上完成。
        if (!link.start()) {
            onError("连接端口 9333 被占用")
            return false
        }
        val dec = VideoDecoder(surface)
        dec.onRendered = { link.lastFrame = android.os.SystemClock.elapsedRealtime() }
        dec.onFirstFrame = {
            if (active.get() && link.approved) {
                link.live = true
                connected = true
                onState("connected")
                onFirstFrame?.invoke()
            }
        }
        var decoderStarted = false
        val videoReceiver = MediaReceiver(Ports.VIDEO, address, link) { frame, peer ->
            if (!active.get()) return@MediaReceiver
            if (decoder == null) return@MediaReceiver
            // 纯保活包（空载荷控制帧）：投屏端在屏幕完全静止、编码器停止产出时
            // 用它证明自己还活着。刷新活跃时间即可，绝不能送进解码器——空输入
            // 会让 MediaCodec 报错并触发 waitingForKeyframe，反而把画面打断。
            if (frame.type != Protocol.TYPE_VIDEO && frame.type != Protocol.TYPE_KEYFRAME) {
                lastFrameAt = System.nanoTime()
                return@MediaReceiver
            }
            if (frame.data.isEmpty()) {
                lastFrameAt = System.nanoTime()
                return@MediaReceiver
            }
            videoPeer = peer
            if (!decoderStarted) {
                // 延迟到接收线程再启动解码器，保证 MediaCodec 的线程亲和
                decoderStarted = dec.start()
                if (!decoderStarted) {
                    onError("视频解码器启动失败")
                    return@MediaReceiver
                }
            }
            val keyframe = frame.type == Protocol.TYPE_KEYFRAME
            // 收包即刷新活跃时间：画面静止时编码器只发极小的 P 帧，解码器可能
            // 不产出新画面（feed 返回 false）。若只在"解出画面"时才刷新，静止
            // 画面会被误判为"投屏端已断开"，5 秒后自己退回等待态。
            lastFrameAt = System.nanoTime()
            dec.feed(frame.data, keyframe, frame.frameId)
        }
        // 端口被本机其他实例占用时返回 false，由界面提示"已有实例在接收"
        // 接收线程启动后可能立刻收到 IDR，必须先准备好状态。
        decoder = dec
        rate.reset()
        statFrames = 0
        statAt = System.nanoTime()
        fps = 0
        connected = false
        lastFrameAt = 0
        videoPeer = null
        active.set(true)
        onState("listening")
        if (!videoReceiver.start()) {
            active.set(false)
            decoder = null
            onError("视频端口被占用，本机可能已有实例在接收")
            return false
        }
        this.videoReceiver = videoReceiver

        // 音频端口被占时仅视频可用，不影响画面
        val audio = AudioPlayer().apply { this.muted = muted }
        player = audio
        val audioReceiver = MediaReceiver(Ports.AUDIO, address, link) { frame, peer ->
            if (active.get() && peer == videoPeer && frame.type == Protocol.TYPE_PCM) audio.feed(frame.data)
        }
        if (audioReceiver.start()) {
            this.audioReceiver = audioReceiver
            if (!audio.start()) onAudioError("声音播放设备不可用，继续接收画面")
        } else onAudioError("UDP 9336 已被占用，继续接收画面")

        return true
    }

    /**
     * 投屏端是否已断开：曾连上、但超过 [timeoutSec] 秒没有收到任何帧。
     * 从未连接过的纯侦听状态不视为超时。
     */
    val link = ReceiveLink()
    fun connectionTimedOut() = link.reset

    fun resetConnection() {
        link.reset = false; link.live = false
        val wasConnected = connected
        connected = false
        lastFrameAt = 0
        videoPeer = null
        fps = 0
        decoder?.reset()
        videoReceiver?.resetReassembler()
        audioReceiver?.resetReassembler()
        player?.flush()
        if (wasConnected) onState("listening")
    }

    /** 静音接收的声音 */
    fun setMuted(value: Boolean) {
        player?.muted = value
    }

    /** 刷新统计信息，由界面定时调用 */
    fun reportStats() {
        if (!active.get()) return
        val receiver = videoReceiver ?: return
        val now = System.nanoTime()
        val totalFrames = decoder?.framesDecoded?.get() ?: 0L
        if (totalFrames == 0L) {
            onStats(StreamStats())
            return
        }
        // 帧率 = 本采样周期内新增帧数 / 周期秒数；首次采样没有基准则显示 0
        if (statAt > 0) {
            val elapsedSec = (now - statAt) / 1_000_000_000.0
            if (elapsedSec >= 0.001) {
                fps = (maxOf(0, totalFrames - statFrames) / elapsedSec).toInt()
            }
        }
        statFrames = totalFrames
        statAt = now
        onStats(
            StreamStats(
                width = decoder?.width ?: 0,
                height = decoder?.height ?: 0,
                fps = fps,
                bitrate = rate.rate(receiver.bytesReceived.get()),
                codec = "H.264",
            ),
        )
    }

    fun stop() {
        link.close()
        active.set(false)
        videoReceiver?.stop()
        videoReceiver = null
        audioReceiver?.stop()
        audioReceiver = null
        player?.stop()
        player = null
        decoder?.stop()
        decoder = null
        connected = false
        lastFrameAt = 0
        videoPeer = null
        onState("idle")
    }
}
