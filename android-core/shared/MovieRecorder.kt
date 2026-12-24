package com.jdjy.litebox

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
    private val nds: Boolean = false,
    private val rawSize: androidx.compose.ui.unit.IntSize? = null,
) {
    private val width = window?.width ?: rawSize?.width ?: if (nds) 512 else 480
    private val height = window?.height ?: rawSize?.height ?: if (nds) 768 else 320
    private val inputs = if (showInputs) VideoInputs(width, height, nds, rawSize != null && !nds) else null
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
    // Without a microphone NDS supplies the entire clock. Host stalls must not
    // create timestamp gaps between otherwise continuous stereo PCM packets.
    private val sampleClock = nds && !withVoice
    private var audioFrames = 0L

    // Freeze elapsed time while the menu is open or the activity is in the background.
    fun elapsedNanos(): Long {
        if (sampleClock) return audioFrames * 1_000_000_000L / 48000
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
        val pts = if (sampleClock) audioFrames * 1_000_000L / 48000 else (now - firstFrame) / 1000
        if (sampleClock) audioFrames += count / 2
        voice?.append(pcm, count, pts)
        if (frames > 0 && pts - lastTimeUs < 30_000L) return
        val captured = if (window != null) window.capture() ?: return else if(filter!=0) {
            val scale=com.jdjy.feedback.DisplayFilters.scale(filter)
            scaler.convert(pixels,240*scale,160*scale,filter)
        } else null
        lastTimeUs = pts
        val full = inputs?.render(pixels, captured ?: pixels.takeIf { rawSize != null }, if (nds || rawSize != null) IntRect(0, 0, width, height) else window?.gameBounds(fit) ?: IntRect(0, 0, width, height)) ?: captured ?: pixels.takeIf { rawSize != null }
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
        for (row in 0 until height / 2) {
            var yi = row * 2 * stride
            var ui = row * u.rowStride
            var vi = row * v.rowStride
            for (col in 0 until width / 2) {
                val pixel = pixels[row * (width / 2) + col]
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
