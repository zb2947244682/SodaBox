package com.jdjy.flashcast.core

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.os.Process
import android.util.Log
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.TimeUnit

/** 网络线程只入队。队列最多存 60ms，播放跟不上时优先保留新声音。 */
class AudioPlayer {
    private val queue = ArrayBlockingQueue<ByteArray>(12)
    private var track: AudioTrack? = null
    private var thread: Thread? = null
    @Volatile private var running = false
    @Volatile var muted = false
        set(value) {
            field = value
            if (value) flush()
        }

    fun start(): Boolean {
        return try {
            val rate = AudioEncoder.SAMPLE_RATE
            val min = AudioTrack.getMinBufferSize(rate, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT)
            check(min > 0)
            val output = AudioTrack.Builder()
                .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
                .setAudioFormat(AudioFormat.Builder().setSampleRate(rate)
                    .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                    .setEncoding(AudioFormat.ENCODING_PCM_16BIT).build())
                .setBufferSizeInBytes(maxOf(min, 5 * Protocol.PCM_BYTES))
                .setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
                .setTransferMode(AudioTrack.MODE_STREAM)
                .build()
            track = output
            output.play()
            running = true
            thread = Thread({ play(output) }, "cast-playback").apply { start() }
            true
        } catch (e: Exception) {
            Log.w("FlashCast.Audio", "playback unavailable", e)
            stop()
            false
        }
    }

    fun feed(data: ByteArray) {
        if (!running || muted || data.size != Protocol.PCM_BYTES) return
        if (!queue.offer(data)) {
            queue.poll()
            queue.offer(data)
        }
    }

    private fun play(output: AudioTrack) {
        Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO)
        try {
            while (running) {
                val pcm = queue.poll(100, TimeUnit.MILLISECONDS) ?: continue
                var pos = 0
                while (running && !muted && pos < pcm.size) {
                    val n = output.write(pcm, pos, pcm.size - pos, AudioTrack.WRITE_BLOCKING)
                    if (n <= 0) break
                    pos += n
                }
            }
        } catch (e: Exception) {
            if (running) Log.w("FlashCast.Audio", "playback stopped", e)
        }
    }

    fun flush() {
        queue.clear()
        runCatching {
            track?.pause()
            track?.flush()
            if (running) track?.play()
        }
    }

    fun stop() {
        running = false
        flush()
        thread?.interrupt()
        runCatching { thread?.join(500) }
        runCatching { track?.release() }
        track = null
        thread = null
    }
}
