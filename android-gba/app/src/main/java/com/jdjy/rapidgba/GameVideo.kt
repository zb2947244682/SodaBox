package com.jdjy.rapidgba

import android.media.*
import androidx.compose.ui.unit.IntRect
import android.os.SystemClock
import java.io.File
import kotlinx.coroutines.*
import kotlinx.coroutines.channels.Channel
import kotlin.time.Duration.Companion.hours

internal val recordingLimitNanos = 2.hours.inWholeNanoseconds

internal class GameVideo(
    private val output: File,
    withVoice: Boolean,
    private val window: WindowFrames?,
    showInputs: Boolean,
) {
    private val width = window?.width ?: 480
    private val height = window?.height ?: 320
    private val inputs = if (showInputs) VideoInputs(width, height) else null
    private val codec = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_VIDEO_AVC)
    private var muxer: MediaMuxer? = null
    private val info = MediaCodec.BufferInfo()
    private var track = -1
    private var frames = 0L
    private var started = false
    private var voice: VoiceTrack? = null
    private var pausedAt = 0L
    private var firstFrame = 0L
    private var lastTimeUs = 0L

    // Freeze elapsed time while the menu is open or the activity is in the background.
    fun elapsedNanos(): Long {
        if (firstFrame == 0L) return 0L
        return (if (pausedAt != 0L) pausedAt else System.nanoTime()) - firstFrame
    }

    fun pause() {
        if (pausedAt != 0L) return
        window?.discardPending()
        voice?.pause()
        pausedAt = System.nanoTime()
    }

    fun resume() {
        if (pausedAt == 0L) return
        voice?.resume()
        if (firstFrame != 0L) firstFrame += System.nanoTime() - pausedAt
        pausedAt = 0L
    }

    init {
        try {
            val format = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width, height)
            format.setInteger(MediaFormat.KEY_COLOR_FORMAT,
                MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible)
            format.setInteger(MediaFormat.KEY_BIT_RATE, if (window == null) 3_000_000 else 5_000_000)
            format.setInteger(MediaFormat.KEY_FRAME_RATE, 30)
            format.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 2)
            codec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            codec.start()
            muxer = MediaMuxer(output.path, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
            voice = VoiceTrack(requireNotNull(output.parentFile), withVoice)
        } catch (e: Exception) {
            close()
            throw e
        }
    }

    private fun drain(timeout: Long): Boolean {
        val index = codec.dequeueOutputBuffer(info, timeout)
        val sink = requireNotNull(muxer)
        if (index == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
            track = sink.addTrack(codec.outputFormat)
            sink.start()
            started = true
        } else if (index >= 0) {
            try {
                if (info.size > 0 && info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG == 0)
                    sink.writeSampleData(track, requireNotNull(codec.getOutputBuffer(index)), info)
                return info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0
            } finally {
                codec.releaseOutputBuffer(index, false)
            }
        }
        return false
    }

    private fun input(): Int {
        val until = SystemClock.elapsedRealtime() + 3000
        while (SystemClock.elapsedRealtime() < until) {
            drain(0)
            val index = codec.dequeueInputBuffer(5000)
            if (index >= 0) return index
        }
        error("Encoder timed out")
    }

    fun observe(mask: Int, turbo: Int) {
        inputs?.observe(mask, turbo)
    }

    private val scaler by lazy { com.jdjy.feedback.VideoScaler(480,320) }
    suspend fun append(pixels: IntArray, fit: Boolean, pcm: ShortArray, count: Int, filter:Int=0) {
        val now = System.nanoTime()
        if (firstFrame == 0L) firstFrame = now
        val pts = (now - firstFrame) / 1000
        voice?.append(pcm, count, pts)
        if (frames > 0 && pts - lastTimeUs < 30_000L) return
        val captured = if (window != null) window.capture() ?: return else if(filter!=0) {
            val scale=com.jdjy.feedback.DisplayFilters.scale(filter)
            scaler.convert(pixels,240*scale,160*scale,filter)
        } else null
        lastTimeUs = pts
        val full = inputs?.render(pixels, captured, window?.gameBounds(fit) ?: IntRect(0, 0, width, height)) ?: captured
        val index = input()
        val planes = requireNotNull(codec.getInputImage(index)).planes
        val (y, u, v) = planes
        if (full != null) {
            check(Engine.yuv(full, width, height,
                y.buffer.slice(), y.rowStride, y.pixelStride,
                u.buffer.slice(), u.rowStride, u.pixelStride,
                v.buffer.slice(), v.rowStride, v.pixelStride))
        } else {
            writeGamePixels(pixels, y, u, v)
        }
        codec.queueInputBuffer(index, 0, width * height * 3 / 2, lastTimeUs, 0)
        frames++
    }

    private fun writeGamePixels(pixels: IntArray, y: Image.Plane, u: Image.Plane, v: Image.Plane) {
        val luma = y.buffer
        val cb = u.buffer
        val cr = v.buffer
        val stride = y.rowStride
        val step = y.pixelStride
        for (row in 0 until 160) {
            var yi = row * 2 * stride
            var ui = row * u.rowStride
            var vi = row * v.rowStride
            for (col in 0 until 240) {
                val pixel = pixels[row * 240 + col]
                val r = pixel shr 16 and 255
                val g = pixel shr 8 and 255
                val b = pixel and 255
                val light = (((66*r + 129*g + 25*b + 128) shr 8) + 16).toByte()
                luma.put(yi, light).put(yi + step, light)
                luma.put(yi + stride, light).put(yi + stride + step, light)
                cb.put(ui, (((-38*r - 74*g + 112*b + 128) shr 8) + 128).toByte())
                cr.put(vi, (((112*r - 94*g - 18*b + 128) shr 8) + 128).toByte())
                yi += 2 * step
                ui += u.pixelStride
                vi += v.pixelStride
            }
        }
    }

    fun finish(): File {
        try {
            voice?.stop()
            check(frames > 0)
            codec.queueInputBuffer(input(), 0, 0, lastTimeUs + 33333,
                MediaCodec.BUFFER_FLAG_END_OF_STREAM)
            val until = SystemClock.elapsedRealtime() + 5000
            while (!drain(10000)) check(SystemClock.elapsedRealtime() < until)
            requireNotNull(muxer).stop()
            started = false
            val combined = voice?.combine(output) ?: return output
            output.delete()
            return combined
        } finally {
            close()
        }
    }

    fun close() {
        voice?.close()
        voice = null
        runCatching { codec.release() }
        if (started) runCatching { muxer?.stop() }
        runCatching { muxer?.release() }
        muxer = null
    }
}

// Network input must never wait for MediaCodec, PixelCopy or the document provider.
internal class LinkMovie(
    ctx: android.content.Context, folder: GameFolder, base: String, voice: Boolean, window: WindowFrames?, inputs: Boolean,
) {
    private class Frame(val pixels: IntArray?, val pcm: ShortArray, val buttons: Int, val rapid: Int, val fit: Boolean)
    private val frames = Channel<Frame>(12, kotlinx.coroutines.channels.BufferOverflow.DROP_OLDEST)
    @Volatile var seconds = 0
        private set
    @Volatile var result: String? = null
        private set
    private val requiresForeground = window != null || voice
    private val writer = CoroutineScope(Dispatchers.IO).launch {
        var temp: File? = null
        var video: GameVideo? = null
        var exported: File? = null
        try {
            val output = File.createTempFile("link-", ".mp4", ctx.cacheDir)
            temp = output
            val active = GameVideo(output, voice, window, inputs)
            video = active
            for (frame in frames) {
                if (frame.pixels == null) {
                    active.pause()
                    continue
                }
                active.resume()
                active.observe(frame.buttons, frame.rapid)
                active.append(frame.pixels, frame.fit, frame.pcm, frame.pcm.size)
                val time = active.elapsedNanos()
                seconds = (time / 1_000_000_000L).toInt()
                if (time >= recordingLimitNanos) break
            }
            video = null // finish releases the encoder even when muxing fails.
            val mp4 = active.finish()
            exported = mp4
            val stamp = java.text.SimpleDateFormat("yyyyMMdd-HHmmss-SSS", java.util.Locale.US).format(java.util.Date())
            folder.exportMovie(ctx, mp4, "$base-联机-$stamp.mp4")
            result = "联机录像已保存至游戏目录"
        } catch (_: Exception) {
            result = "联机录像未保存，请检查录制时长、权限和可用空间"
        } finally {
            frames.close()
            video?.close()
            temp?.delete()
            exported?.delete()
        }
    }
    fun submit(pixels: IntArray, buttons: Int, rapid: Int, fit: Boolean, foreground: Boolean, pcm: ShortArray, count: Int) {
        val copy = if (requiresForeground && !foreground) null else pixels.copyOf()
        frames.trySend(Frame(copy, pcm.copyOf(count), buttons, rapid, fit))
    }
    fun stop() { frames.close() }
    suspend fun finish() {
        stop()
        withContext(NonCancellable) { writer.join() }
    }
}
