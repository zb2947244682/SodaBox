package com.jdjy.litebox

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import java.io.Closeable

// melonDS resamples the DS mixer before ReadOutput. The AAC encoder uses this rate too.
internal const val DS_OUTPUT_HZ = 48000
internal class DsSpeaker : Closeable {
    private val stereo = AudioFormat.CHANNEL_OUT_STEREO
    private val pcm = AudioFormat.ENCODING_PCM_16BIT
    private val track = AudioTrack.Builder()
        .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).build())
        .setAudioFormat(AudioFormat.Builder().setSampleRate(DS_OUTPUT_HZ)
            .setChannelMask(stereo).setEncoding(pcm).build())
        .setBufferSizeInBytes(maxOf(24576, AudioTrack.getMinBufferSize(DS_OUTPUT_HZ, stereo, pcm)))
        .build()
    private val primeFrames = minOf(DS_OUTPUT_HZ / 15, track.bufferSizeInFrames / 2)
    private var queued = 0
    private var lastUnderrun = 0
    private var silent = false
    val underruns get() = track.underrunCount
    val rate get() = track.sampleRate

    fun pause() {
        track.pause()
        track.flush()
        queued = 0
    }

    // Start with a short cushion. Never block trying to fill an unstarted track.
    fun write(samples: ShortArray, count: Int, muted: Boolean): Int {
        require(count in 0..samples.size && count % 2 == 0)
        if (silent != muted) {
            track.setVolume(if (muted) 0f else 1f)
            silent = muted
        }
        // After a scheduling stall, refill once instead of restarting on each tiny write.
        val current = track.underrunCount
        if (queued >= primeFrames && current != lastUnderrun) pause()
        lastUnderrun = current
        var offset = 0
        var retries = 0
        while (offset < count) {
            val remaining = if (queued < primeFrames)
                minOf(count-offset, (primeFrames-queued)*2) else count-offset
            val n = track.write(samples, offset, remaining, AudioTrack.WRITE_BLOCKING)
            // A paused track may briefly reject writes while flush completes.
            if (n == 0 && retries++ < 5) {
                android.os.SystemClock.sleep(2)
                continue
            }
            retries = 0
            check(n > 0) { "AudioTrack.write returned $n" }
            offset += n
            if (queued < primeFrames) {
                queued += n/2
                if (queued >= primeFrames) track.play()
            }
        }
        return offset
    }

    override fun close() = track.release()
}
