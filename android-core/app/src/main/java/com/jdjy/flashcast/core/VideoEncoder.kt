package com.jdjy.flashcast.core

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.Process
import android.util.Log
import android.view.Surface
import com.jdjy.flashcast.BuildConfig
import java.util.concurrent.atomic.AtomicLong

/**
 * H.264 硬件编码器：接收一个 [Surface]（由 VirtualDisplay 输出画面），
 * 输出 Annex-B 码流并通过 [onPacket] 回调交给网络层。
 *
 * 关键帧间隔约一秒，低延迟模式优先实时编码、禁用 B 帧，保持目标码率。
 *
 * ## 线程模型（关键）
 *
 * [MediaCodec.setCallback] 只传回调、不传 Handler 时，回调会挂在**调用线程**的
 * Looper 上。之前的实现是在主线程 start 的，于是每一次 `onOutputBufferAvailable`
 * 都在主线程执行——而主线程同时还要跑 Compose 重组、触摸事件、系统广播。
 *
 * 这有两个致命后果：
 * 1. 主线程一旦被系统降优先级（应用退到后台、省电策略、被其它组件占用），
 *    输出 buffer 就无法被及时取走和释放。编码器的输出队列被填满后停止消费
 *    输入帧，VirtualDisplay 的送帧队列随之堵死，SurfaceFlinger 报
 *    `dequeueBuffer failed ... error: -19`(ENODEV)。
 * 2. 主线程被冻结（Android 12+ 的 cached app freezer）时，编码器回调彻底停摆，
 *    表现就是"进程还活着、心跳还在发、但画面一个字节都没有"。
 *
 * 因此这里为编码器单独开一条 [HandlerThread]（优先级 THREAD_PRIORITY_DISPLAY），
 * 所有 MediaCodec 回调与 UDP 发送都在该线程完成，完全不依赖主线程的调度。
 */
class VideoEncoder(
    private val encoderName: String?,
    private val width: Int,
    private val height: Int,
    private val fps: Int,
    private val bitrate: Int,
    private val lowLatency: Boolean,
    private val onPacket: (data: ByteArray, keyframe: Boolean) -> Unit,
    private val onOutputFormatChanged: ((width: Int, height: Int) -> Unit)? = null,
    private val onError: ((String) -> Unit)? = null,
) {
    companion object {
        private const val TAG = "FlashCast.VideoEncoder"
        private val MIME: String = MediaFormat.MIMETYPE_VIDEO_AVC

        /** I 帧间隔（秒）。PC 版 g = fps，即 1 秒。 */
        private const val KEY_FRAME_INTERVAL_SEC: Int = 1

        /**
         * 关键帧请求的最小间隔（毫秒）。
         *
         * 上层在"画面静默"时会给每个心跳周期（1 秒）请求一次关键帧，用来让
         * 中途接入的接收端尽快出画面。但 MTK 硬件编码器（c2.mtk.avc.encoder）
         * 处理 `requestSyncFrame` 时会重配码率控制、重建 IDR 所需的参考帧表，
         * **每秒一次**的高频请求会让编码器内部的输入队列反复重建，实测正是
         * 这条路径把 GraphicBufferSource 的 BufferQueue 推到了 abandoned 状态
         * （SurfaceFlinger 随后每帧报 ENODEV，编码器从此再也取不到像素）。
         *
         * 这里硬性节流：同一秒内的多次请求合并为一次，且至少在 3 秒后才允许
         * 下一次。静止画面下接收端本来也只需要"能等到一个 IDR"，3 秒足够。
         */
        private const val KEYFRAME_REQUEST_MIN_INTERVAL_MS: Long = 3000L

        /**
         * 关键帧守护周期（毫秒）。
         *
         * 超过这么久没有输出过 IDR 就主动请求一个，保证接收端任何时候接入
         * 都能在数秒内出画面。取值明显大于 1 秒的 I 帧间隔，避免与编码器
         * 自身的关键帧调度叠加（叠加会变成高频 requestSyncFrame）。
         */
        private const val KEYFRAME_GUARD_INTERVAL_MS: Long = 5000L

        /** H.264 NAL 单元类型 */
        private const val NAL_SLICE_IDR: Int = 5
        private const val NAL_SEI: Int = 6
        private const val NAL_SPS: Int = 7
        private const val NAL_PPS: Int = 8
    }

    /** 编码器的输入 Surface，交给 VirtualDisplay 作为输出目标 */
    @Volatile
    var inputSurface: Surface? = null
        private set

    /**
     * 编码器实例。
     *
     * **必须由本对象强引用持有**。曾经这里是个隐患：`start()` 里只用局部变量
     * 保存 `MediaCodec`，本字段从头到尾没被赋过值（只有 `release()` 里赋 null）。
     * 结果编码器没有任何强引用，Java 堆一旦发生 GC，`FinalizerDaemon` 就会把
     * 它回收并调用 `release()`——底层 `GraphicBufferSource` 随之 disconnect，
     * BufferQueue 变成 abandoned，采集链路瞬间死亡。
     *
     * 实测日志特征（OPPO ColorOS / Android 17）：
     * ```
     * 19087 19087 D MediaCodec: [c2.mtk.avc.encoder] release   ← FinalizerDaemon
     * 19075 22167 D BufferQueueConsumer: [GraphicBufferSource] disconnect
     * ...    E Surface: queueBuffer: error queuing buffer, -19
     * ```
     * 线程号是 `FinalizerDaemon` 而非 `flashcast-codec`，即 GC 所致，不是系统回收。
     * 前台时 GC 惰性所以看不出问题；一退后台内存压力上来就立刻爆掉。
     */
    @Volatile
    private var codec: MediaCodec? = null

    /**
     * 编码器专用线程。
     *
     * 每次 [start] 重新创建、[release] 时销毁：MediaCodec 的输入队列与这条线程
     * 的生命周期严格绑定，复用同一个 Handler 去承载新 codec 的回调在重建场景下
     * 会收到已失效 codec 的残留消息。
     */
    private var codecThread: HandlerThread? = null
    private var codecHandler: Handler? = null

    val bytesEncoded = AtomicLong(0)
    val framesEncoded = AtomicLong(0)

    /**
     * 已送入编码器的输入帧计数（来自 [MediaCodec.OnFrameRenderedListener]）。
     *
     * 这是判断"采集链路是否还活着"的**独立信号**，与 [framesEncoded]（输出）不同：
     *
     * | framesSubmitted | framesEncoded | 含义 |
     * |---|---|---|
     * | 在增长 | 不增长 | 画面真的静止，编码器丢弃相同帧 —— 正常 |
     * | 停滞 | 停滞 | VirtualDisplay 不再送帧，链路已断 —— 必须重建 |
     *
     * 只看"多久没有输出"无法区分这两种情况，会把用户的正常静止误判为故障。
     */
    val framesSubmitted = AtomicLong(0)

    @Volatile
    private var running = false

    /** 首个关键帧是否已输出（接收端必须先拿到 IDR 才能解码） */
    @Volatile
    var keyframeEmitted: Boolean = false
        private set

    /**
     * 最后一次成功送出编码数据的时刻（毫秒时间戳）。
     *
     * 上层据此判断"采集链路是否还活着"。注意：屏幕完全静止时硬件编码器本来
     * 就不产出数据，因此**不能**用这个值直接判定故障，必须配合较长的阈值。
     */
    @Volatile
    var lastOutputAt: Long = 0
        private set

    /**
     * 编码器上报的致命错误。非空表示这个实例已经不可用，需要整条链路重建。
     * 由上层（SenderSession）读取并触发重建，编码器自身不做恢复尝试。
     */
    @Volatile
    var lastError: String? = null
        private set

    /** 上次请求关键帧的时间，用于节流 */
    private val lastKeyframeRequestAt = AtomicLong(0)

    /** 缓存的 SPS+PPS。部分设备的关键帧不内含参数集，发送 IDR 前需要补上 */
    @Volatile
    private var cachedConfig: ByteArray? = null

    /** 上一次输出关键帧的时间，用于周期性强制补发（接收端晚到也能出画面） */
    @Volatile
    private var lastKeyframeAt: Long = 0

    /** 关键帧守护线程：保证接收端中途接入时也能等到一个 IDR */
    private var keyframeGuard: Thread? = null

    /** 启动编码器。成功返回 true。 */
    fun start(): Boolean {
        try {
            val format = MediaFormat.createVideoFormat(MIME, width, height).apply {
                setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)
                setInteger(MediaFormat.KEY_BIT_RATE, bitrate)
                if (lowLatency) {
                    setInteger(MediaFormat.KEY_PRIORITY, 0)
                    setInteger(MediaFormat.KEY_MAX_B_FRAMES, 0)
                }
                setInteger(MediaFormat.KEY_FRAME_RATE, fps)
                setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, KEY_FRAME_INTERVAL_SEC)
                // 宽高必须为偶数（yuv420p 要求），否则多数编码器会拒绝配置
            }
            val c = if (encoderName != null) {
                MediaCodec.createByCodecName(encoderName)
            } else {
                MediaCodec.createEncoderByType(MIME)
            }
            // 立刻交给字段持有：下面任何一步抛异常，release() 都能正确回收；
            // 更重要的是让编码器始终有强引用，避免被 GC 的 FinalizerDaemon
            // 抢先释放（详见 codec 字段的注释）。
            codec = c
            c.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            inputSurface = c.createInputSurface()

            // 回调统一投递到编码器专用线程，绝不占用主线程（见类注释）
            val handler = ensureCodecThread()

            /*
             * 统计"有多少帧被送进了编码器"。
             *
             * OnFrameRenderedListener 会在编码器消费掉一帧 Surface 输入时回调，
             * 因此这个计数是判断采集链路死活的**独立信号**，与"是否产出数据"无关：
             *
             * - framesSubmitted 在涨、framesEncoded 不涨 → 画面真的静止（编码器
             *   丢弃了相同像素），属于正常，不能重建；
             * - framesSubmitted 停滞 → VirtualDisplay 已经不再送帧，链路已断，
             *   必须重建。
             *
             * 没有这个信号时，只能靠"多久没输出"，无法区分上述两种情况。
             */
            try {
                c.setOnFrameRenderedListener(
                    { _, _, _ -> framesSubmitted.incrementAndGet() },
                    handler,
                )
            } catch (_: Exception) {
                // 个别 ROM 不支持该监听，退化为仅靠输出判据
            }

            c.setCallback(object : MediaCodec.Callback() {
                override fun onInputBufferAvailable(codec: MediaCodec, index: Int) {
                    // Surface 输入模式由系统直接送帧，无需应用层填充
                }

                override fun onOutputBufferAvailable(codec: MediaCodec, index: Int, info: MediaCodec.BufferInfo) {
                    handleOutput(codec, index, info)
                }

                override fun onOutputFormatChanged(codec: MediaCodec, newFormat: MediaFormat) {
                    val w = newFormat.getInteger(MediaFormat.KEY_WIDTH)
                    val h = newFormat.getInteger(MediaFormat.KEY_HEIGHT)
                    onOutputFormatChanged?.invoke(w, h)
                }

                override fun onError(codec: MediaCodec, e: MediaCodec.CodecException) {
                    if (BuildConfig.DEBUG) Log.e(TAG, "codec error", e)
                    // running 已为 false 说明是主动 stop 引发的回调，不是故障
                    if (!running) return
                    running = false
                    val text = e.message ?: "编码器异常"
                    lastError = text
                    onError?.invoke(text)
                }
            }, handler)

            // start 过程中便可能收到 SPS/PPS，不能因 running 尚未置位而丢失。
            running = true
            c.start()
            lastError = null
            lastOutputAt = System.currentTimeMillis()
            if (BuildConfig.DEBUG) Log.i(TAG, "encoder started: $encoderName ${width}x$height @${fps}fps")
            // 立即请求一个关键帧，接收端可尽快出画面
            requestKeyframe(force = true)
            startKeyframeGuard()
            return true
        } catch (e: Exception) {
            Log.e(TAG, "start failed", e)
            lastError = e.message ?: e.javaClass.simpleName
            running = false
            release()
            return false
        }
    }

    /** 取得（必要时创建）编码器专用线程的 Handler */
    private fun ensureCodecThread(): Handler {
        codecHandler?.let { return it }
        val thread = HandlerThread("flashcast-codec", Process.THREAD_PRIORITY_DISPLAY)
        thread.start()
        val handler = Handler(thread.looper)
        codecThread = thread
        codecHandler = handler
        return handler
    }

    /**
     * 启动关键帧守护线程。
     *
     * 系统的 KEY_I_FRAME_INTERVAL 只是"建议"，部分 ROM 在画面静止时会长时间不产
     * 出 IDR。接收端若在投屏中途启动，就会一直等不到可解码的帧。这里主动补发。
     *
     * 周期取 [KEYFRAME_GUARD_INTERVAL_MS]（5 秒）而非 2 秒：这个守护与上层的
     * 静默心跳会叠加，两者都取短周期时会把 `requestSyncFrame` 变成每秒数次，
     * 反而压垮编码器（见 [KEYFRAME_REQUEST_MIN_INTERVAL_MS] 的说明）。
     */
    private fun startKeyframeGuard() {
        if (keyframeGuard != null) return
        keyframeGuard = Thread({
            while (running) {
                try {
                    Thread.sleep(KEYFRAME_GUARD_INTERVAL_MS)
                } catch (_: InterruptedException) {
                    break
                }
                if (!running) break
                if (System.currentTimeMillis() - lastKeyframeAt >= KEYFRAME_GUARD_INTERVAL_MS) {
                    requestKeyframe()
                }
            }
        }, "keyframe-guard").apply {
            isDaemon = true
            start()
        }
    }

    /**
     * 请求输出一个关键帧。
     *
     * @param force 为 true 时跳过节流（仅在启动阶段使用）。运行期的请求一律
     *              受 [KEYFRAME_REQUEST_MIN_INTERVAL_MS] 约束，避免高频
     *              `requestSyncFrame` 打断编码器内部队列。
     */
    fun changeBitrate(rate: Int) {
        codecHandler?.post {
            runCatching { codec?.setParameters(android.os.Bundle().apply {
                putInt(MediaCodec.PARAMETER_KEY_VIDEO_BITRATE, rate)
            }) }.onFailure { Log.w(TAG, "Adaptive bitrate unsupported", it) }
        }
    }

    fun requestKeyframe(force: Boolean = false) {
        if (!force) {
            val now = System.currentTimeMillis()
            val last = lastKeyframeRequestAt.get()
            if (now - last < KEYFRAME_REQUEST_MIN_INTERVAL_MS) return
            // 并发请求时只让一个通过
            if (!lastKeyframeRequestAt.compareAndSet(last, now)) return
        } else {
            lastKeyframeRequestAt.set(System.currentTimeMillis())
        }
        val task: () -> Unit = {
            try {
                val params = Bundle()
                params.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0)
                codec?.setParameters(params)
            } catch (_: Exception) {
            }
        }
        // setParameters 走编码器线程，避免与 handleOutput / release 竞争
        val handler = codecHandler
        if (handler != null) handler.post(task) else task()
    }

    private fun handleOutput(codec: MediaCodec, index: Int, info: MediaCodec.BufferInfo) {
        // running=false 说明本对象已进入停止流程，底层 codec 可能已被 release，
        // 此时任何 releaseOutputBuffer / getOutputBuffer 都会抛
        // IllegalStateException，只需尽力归还缓冲后返回。
        if (!running) {
            runCatching { codec.releaseOutputBuffer(index, false) }
            return
        }
        if (index < 0) return
        try {
            // 只在复制期间占用硬件输出缓冲，避免大关键帧的网络发送堵住编码器。
            val bytes = try {
                val buf = codec.getOutputBuffer(index) ?: return
                if (info.size <= 0) return
                buf.position(info.offset)
                buf.limit(info.offset + info.size)
                ByteArray(info.size).also { buf.get(it) }
            } finally {
                codec.releaseOutputBuffer(index, false)
            }

            if (info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG != 0) {
                // 这是 SPS/PPS 参数集，不是媒体数据。缓存下来，供不含参数集的关键帧补发。
                cachedConfig = bytes
                return
            }

            val isKeyframe = info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME != 0
            if (isKeyframe) {
                // 关键帧必须自带 SPS/PPS，否则对端解码器无法初始化。
                //
                // 这里把参数集**拼进同一帧**发送，而不是先单独发一个 32 字节的参数集帧：
                // 对端遇到"纯参数集"的包会因为缺少切片数据而解码报错，多数解码器实现
                // （包括 PC 版的 H264Decoder）会因此重置上下文，紧接着真正的 IDR 到达时
                // 解码器已经不记得参数集了，画面永远出不来。
                val cfg = cachedConfig
                val payload = if (cfg != null && !containsNal(bytes, NAL_SPS)) {
                    ByteArray(cfg.size + bytes.size).also { merged ->
                        System.arraycopy(cfg, 0, merged, 0, cfg.size)
                        System.arraycopy(bytes, 0, merged, cfg.size, bytes.size)
                    }
                } else {
                    bytes
                }
                keyframeEmitted = true
                lastKeyframeAt = System.currentTimeMillis()
                lastOutputAt = lastKeyframeAt
                onPacket(payload, true)
            } else {
                lastOutputAt = System.currentTimeMillis()
                onPacket(bytes, false)
            }
            bytesEncoded.addAndGet(info.size.toLong())
            framesEncoded.incrementAndGet()
        } catch (e: Exception) {
            if (BuildConfig.DEBUG) Log.w(TAG, "handle output failed", e)
        }
    }

    /**
     * 检查 Annex-B 码流中是否含有指定类型的 NAL 单元。
     * 扫描所有起始码（00 00 01 或 00 00 00 01），取其后的 nal_unit_type。
     */
    private fun containsNal(data: ByteArray, nalType: Int): Boolean {
        var i = 0
        while (i + 3 < data.size) {
            if (data[i] == 0.toByte() && data[i + 1] == 0.toByte() && data[i + 2] == 1.toByte()) {
                if (i + 3 < data.size && (data[i + 3].toInt() and 0x1F) == nalType) return true
                i += 3
                continue
            }
            i++
        }
        return false
    }

    fun stop() {
        running = false
        keyframeGuard?.interrupt()
        keyframeGuard = null
        release()
    }

    fun release() {
        try {
            codec?.stop()
        } catch (_: Exception) {
        }
        try {
            codec?.release()
        } catch (_: Exception) {
        }
        codec = null
        inputSurface?.let { runCatching { it.release() } }
        inputSurface = null
        // 编码器线程随 codec 一起销毁：留着会继续投递已失效 codec 的消息
        codecThread?.let { thread ->
            runCatching { thread.quitSafely() }
        }
        codecThread = null
        codecHandler = null
        cachedConfig = null
    }

    val isRunning: Boolean
        get() = running
}