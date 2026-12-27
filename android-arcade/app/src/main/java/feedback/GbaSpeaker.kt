package com.jdjy.feedback

import android.media.AudioTrack

// 48 kHz stereo. Prime with actual game samples, never advance the core for padding.
internal class GbaSpeaker(private val track: AudioTrack) {
    private val threshold = minOf(4800, track.bufferSizeInFrames)
    private val prime = ShortArray(threshold * 2)
    private var writtenFrames = 0
    private var buffered = 0
    private var playing = false
    private val fade = GbaFadeIn()

    init {
        if (android.os.Build.VERSION.SDK_INT >= 31) runCatching { track.setStartThresholdInFrames(threshold) }
    }

    fun write(samples: ShortArray, count: Int) {
        if (count <= 0) return
        val data = fade.apply(samples, count)
        var offset = 0
        if (!playing) {
            // Keep partial prefill out of AudioTrack: a stopped track may retain
            // data across flush and refuse more writes until playback begins.
            offset = minOf(count, prime.size - buffered)
            data.copyInto(prime, buffered, 0, offset)
            buffered += offset
            if (buffered < prime.size) return
            track.play()
            playing = true
            send(prime, 0, prime.size)
        }
        send(data, offset, count)
    }

    private fun send(samples: ShortArray, from: Int, end: Int) {
        var offset = from
        while (offset < end) {
            val written = track.write(samples, offset, end - offset)
            if (written <= 0) return
            writtenFrames += written / 2
            offset += written
        }
    }

    // The OS playback clock can drift relative to the frame timer. Only reclaim
    // spare sleep time when audio is low. Never skip a sample or change pitch.
    fun refillNanos(): Long {
        if (!playing) return 0
        val queued = writtenFrames - track.playbackHeadPosition
        if (queued !in 0 until threshold - 800) return 0
        return minOf(6_000_000L, (threshold - 800 - queued) * 10_000L)
    }

    fun reset() {
        if (playing) {
            track.pause()
            track.flush()
        }
        writtenFrames = 0
        playing = false
        buffered = 0
        fade.reset()
    }
}

// Ramp both channels together over 20 ms. Recording and streaming keep the original PCM.
internal class GbaFadeIn {
    private val scratch = ShortArray(4096)
    private var position = 0
    fun reset() { position = 0 }

    fun apply(samples: ShortArray, count: Int): ShortArray {
        if (position >= 960) return samples
        samples.copyInto(scratch, endIndex = count)
        for (i in 0 until count step 2) {
            if (position >= 960) break
            scratch[i] = (samples[i] * position / 960).toShort()
            scratch[i + 1] = (samples[i + 1] * position / 960).toShort()
            position++
        }
        return scratch
    }
}
