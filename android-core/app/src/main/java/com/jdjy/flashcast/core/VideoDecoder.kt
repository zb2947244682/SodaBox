package com.jdjy.flashcast.core

import android.media.MediaCodec
import android.media.MediaFormat
import android.util.Log
import android.view.Surface
import com.jdjy.flashcast.BuildConfig
import java.util.concurrent.atomic.AtomicLong

/**
 * H.264 解码器：接收 Annex-B 码流，解码到 [Surface] 直接显示（零拷贝）。
 *
 * 与 PC 版 H264Decoder 对齐的行为：
 * - 必须先拿到关键帧才开始送解码器，避免用残缺的参考帧链解出花屏
 * - 解码出错时重置解码器，丢弃数据直到下一个关键帧到来
 *
 * [feed] 运行在 UDP 接收线程；[MediaCodec] 在该线程创建并使用，保证线程亲和。
 */
class VideoDecoder(private val surface: Surface) {
    companion object {
        private const val TAG = "FlashCast.VideoDecoder"
        private val MIME: String = MediaFormat.MIMETYPE_VIDEO_AVC
        private const val DEQUEUE_TIMEOUT_US: Long = 8_000L
        /** 解码输入时间戳的递增步长（微秒），仅用于维持帧顺序 */
        private const val PTS_STEP_US: Long = 33_333L
    }

    private var codec: MediaCodec? = null

    @Volatile
    private var started = false

    /** 正在等待关键帧：此时丢弃所有非关键帧数据 */
    @Volatile
    private var waitingForKeyframe = true

    @Volatile
    var width: Int = 0
        private set

    @Volatile
    var height: Int = 0
        private set

    val framesDecoded = AtomicLong(0)
    private var ptsUs: Long = 0
    private var nextFrameId = 0

    /** 首帧渲染时的回调（运行在接收线程） */
    var onRendered: (() -> Unit)? = null
    var onFirstFrame: (() -> Unit)? = null

    @Volatile
    private var firstFrameShown = false

    fun start(): Boolean {
        return try {
            val c = MediaCodec.createDecoderByType(MIME)
            // 初始宽高仅为占位，解码器收到 SPS 后会通过 INFO_OUTPUT_FORMAT_CHANGED 给出真实值
            val format = MediaFormat.createVideoFormat(MIME, 1920, 1080).apply {
                // 原生分辨率的 IDR 可能超过解码器按 1080P 推算的默认输入容量。
                setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, 4 * 1024 * 1024)
            }
            codec = c
            c.configure(format, surface, null, 0)
            c.start()
            started = true
            waitingForKeyframe = true
            firstFrameShown = false
            ptsUs = 0
            true
        } catch (e: Exception) {
            Log.e(TAG, "start failed", e)
            release()
            false
        }
    }

    /**
     * 送入一帧（Annex-B，含起始码）。
     * @param keyframe 该帧是否为关键帧（由传输层帧类型决定）
     * @return true 表示这一帧被送入了解码器
     */
    fun feed(data: ByteArray, keyframe: Boolean, frameId: Int): Boolean {
        val c = codec ?: return false
        if (!started) return false
        // 等待关键帧期间丢弃所有 P 帧：它们参考的帧已丢失，解码只会得到花屏
        // 只在成功入队后推进序号。网络丢帧和本地输入拥堵都会破坏参考链。
        if (frameId != nextFrameId) waitingForKeyframe = true
        drainOutput()
        if (waitingForKeyframe && !keyframe) return false

        val index = try {
            c.dequeueInputBuffer(DEQUEUE_TIMEOUT_US)
        } catch (e: Exception) {
            onDecodeError(e)
            return false
        }
        if (index < 0) return false

        val buf = c.getInputBuffer(index)
        if (buf == null || data.size > buf.remaining()) {
            // 输入缓冲容量不足（异常大的帧）：放弃该帧
            try {
                c.queueInputBuffer(index, 0, 0, 0, 0)
            } catch (_: Exception) {
            }
            return false
        }
        try {
            buf.clear()
            buf.put(data)
            // Annex-B 流的参数集（SPS/PPS）可直接随帧送入，解码器自行解析
            ptsUs += PTS_STEP_US
            c.queueInputBuffer(index, 0, data.size, ptsUs, 0)
            nextFrameId = frameId + 1
            waitingForKeyframe = false
        } catch (e: Exception) {
            onDecodeError(e)
            return false
        }
        drainOutput()
        return true
    }

    /** 排空已解码的输出并送显 */
    private fun drainOutput() {
        val c = codec ?: return
        val info = MediaCodec.BufferInfo()
        while (true) {
            val index = try {
                c.dequeueOutputBuffer(info, 0)
            } catch (e: Exception) {
                onDecodeError(e)
                return
            }
            when {
                index == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> {
                    val f = c.outputFormat
                    try {
                        width = f.getInteger(MediaFormat.KEY_WIDTH)
                        height = f.getInteger(MediaFormat.KEY_HEIGHT)
                    } catch (_: Exception) {
                    }
                }
                index == MediaCodec.INFO_TRY_AGAIN_LATER -> return
                index < 0 -> {
                    // INFO_OUTPUT_BUFFERS_CHANGED 等其他状态，继续排空
                }
                else -> {
                    val render = info.size > 0 && info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG == 0
                    try {
                        c.releaseOutputBuffer(index, render)
                    } catch (_: Exception) {
                    }
                    if (render) {
                        framesDecoded.incrementAndGet()
                        onRendered?.invoke()
                        if (!firstFrameShown) {
                            firstFrameShown = true
                            try {
                                onFirstFrame?.invoke()
                            } catch (e: Exception) {
                                if (BuildConfig.DEBUG) Log.w(TAG, "onFirstFrame failed", e)
                            }
                        }
                    }
                }
            }
        }
    }

    /**
     * 投屏端断开或新会话到来时调用：回到"等待关键帧"状态。
     * 与 PC 版 reset_connection 行为一致。
     */
    fun reset() {
        waitingForKeyframe = true
        firstFrameShown = false
        framesDecoded.set(0)
        ptsUs = 0
        try {
            codec?.flush()
        } catch (_: Exception) {
        }
    }

    /** 解码出错：重置解码器，丢弃数据直到下一个关键帧 */
    private fun onDecodeError(e: Exception) {
        if (BuildConfig.DEBUG) Log.w(TAG, "decode error, resetting", e)
        waitingForKeyframe = true
        try {
            codec?.flush()
        } catch (_: Exception) {
        }
    }

    fun stop() {
        release()
    }

    fun release() {
        started = false
        val c = codec ?: return
        codec = null
        try {
            c.stop()
        } catch (_: Exception) {
        }
        try {
            c.release()
        } catch (_: Exception) {
        }
    }
}
