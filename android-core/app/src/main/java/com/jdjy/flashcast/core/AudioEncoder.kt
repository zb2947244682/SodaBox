package com.jdjy.flashcast.core

import android.annotation.SuppressLint
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioPlaybackCaptureConfiguration
import android.media.AudioRecord
import android.media.MediaRecorder
import android.media.projection.MediaProjection
import android.os.Process
import android.util.Log

/** 48 kHz S16LE。每个 UDP 包独立携带 5 ms 双声道 PCM，无需等待编解码。 */
class AudioEncoder(
    private val onPacket: (ByteArray) -> Unit,
    private val onError: (String) -> Unit,
) {
    companion object {
        const val SAMPLE_RATE = 48_000
    }

    private var record: AudioRecord? = null
    private var thread: Thread? = null
    @Volatile private var running = false

    @SuppressLint("MissingPermission") // MainActivity 在申请投屏前请求 RECORD_AUDIO
    fun start(mic: Boolean, projection: MediaProjection): Boolean {
        try {
            val mask = if (mic) AudioFormat.CHANNEL_IN_MONO else AudioFormat.CHANNEL_IN_STEREO
            val format = AudioFormat.Builder()
                .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setSampleRate(SAMPLE_RATE)
                .setChannelMask(mask)
                .build()
            val minimum = AudioRecord.getMinBufferSize(SAMPLE_RATE, mask, AudioFormat.ENCODING_PCM_16BIT)
            check(minimum > 0)
            val builder = AudioRecord.Builder()
                .setAudioFormat(format)
                .setBufferSizeInBytes(maxOf(minimum * 2, Protocol.PCM_BYTES * 8))
            if (mic) {
                builder.setAudioSource(MediaRecorder.AudioSource.MIC)
            } else {
                builder.setAudioPlaybackCaptureConfig(
                    AudioPlaybackCaptureConfiguration.Builder(projection)
                        .addMatchingUsage(AudioAttributes.USAGE_MEDIA)
                        .addMatchingUsage(AudioAttributes.USAGE_GAME)
                        .addMatchingUsage(AudioAttributes.USAGE_UNKNOWN)
                        .build(),
                )
            }
            val source = builder.build()
            record = source
            source.startRecording()
            check(source.recordingState == AudioRecord.RECORDSTATE_RECORDING)
            running = true
            thread = Thread({ capture(source, mic) }, "cast-pcm").apply { start() }
            return true
        } catch (e: Exception) {
            Log.w("FlashCast.Audio", "capture unavailable", e)
            stop()
            onError("声音采集启动失败，已仅投画面，请检查录音权限")
            return false
        }
    }

    private fun capture(source: AudioRecord, mono: Boolean) {
        Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO)
        val pcm = ByteArray(Protocol.PCM_BYTES)
        val needed = if (mono) pcm.size / 2 else pcm.size
        try {
            while (running) {
                var offset = 0
                while (running && offset < needed) {
                    val count = source.read(pcm, offset, needed - offset, AudioRecord.READ_BLOCKING)
                    check(count > 0) { "AudioRecord.read: $count" }
                    offset += count
                }
                if (!running) break
                if (mono) {
                    for (i in needed - 2 downTo 0 step 2) {
                        val lo = pcm[i]
                        val hi = pcm[i + 1]
                        pcm[i * 2] = lo
                        pcm[i * 2 + 1] = hi
                        pcm[i * 2 + 2] = lo
                        pcm[i * 2 + 3] = hi
                    }
                }
                onPacket(pcm)
            }
        } catch (e: Exception) {
            if (running) {
                Log.w("FlashCast.Audio", "capture stopped", e)
                onError("声音采集中断，画面继续投屏")
            }
        }
    }

    fun stop() {
        running = false
        runCatching { record?.stop() }
        runCatching { thread?.join(500) }
        runCatching { record?.release() }
        thread = null
        record = null
    }
}
