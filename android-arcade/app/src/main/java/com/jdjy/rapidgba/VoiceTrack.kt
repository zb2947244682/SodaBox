package com.jdjy.rapidgba

import android.annotation.SuppressLint
import android.media.*
import android.os.SystemClock
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

// Encode the same 48 kHz stereo PCM that goes to AudioTrack, before playback mute.
@SuppressLint("MissingPermission") // The recording dialog checks RECORD_AUDIO for withVoice only.
internal class VoiceTrack(cache: File, withVoice: Boolean) {
    private val audio = File.createTempFile("audio-", ".m4a", cache)
    private val encoder = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_AUDIO_AAC)
    private var muxer: MediaMuxer? = null
    private var track = -1
    private var mic: AudioRecord? = null
    private val speech = ShortArray(1024)
    private val info = MediaCodec.BufferInfo()
    private var samples = 0L

    init {
        try {
            val format = MediaFormat.createAudioFormat(MediaFormat.MIMETYPE_AUDIO_AAC, 48000, 2)
            format.setInteger(MediaFormat.KEY_AAC_PROFILE, MediaCodecInfo.CodecProfileLevel.AACObjectLC)
            format.setInteger(MediaFormat.KEY_BIT_RATE, 160000)
            encoder.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            encoder.start()
            muxer = MediaMuxer(audio.path, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
            if (withVoice) {
                val mono = AudioFormat.CHANNEL_IN_MONO
                val pcm = AudioFormat.ENCODING_PCM_16BIT
                mic = AudioRecord(MediaRecorder.AudioSource.MIC, 48000, mono, pcm,
                    maxOf(16384, AudioRecord.getMinBufferSize(48000, mono, pcm)))
                resume()
            }
        } catch (e: Exception) {
            close()
            throw e
        }
    }

    fun pause() { mic?.stop() }
    fun resume() {
        mic?.let {
            it.startRecording()
            check(it.recordingState == AudioRecord.RECORDSTATE_RECORDING)
        }
    }

    private fun drain(waitUs: Long): Boolean {
        val sink = requireNotNull(muxer)
        val index = encoder.dequeueOutputBuffer(info, waitUs)
        if (index == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
            track = sink.addTrack(encoder.outputFormat)
            sink.start()
        } else if (index >= 0) {
            try {
                if (info.size > 0 && info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG == 0)
                    sink.writeSampleData(track, requireNotNull(encoder.getOutputBuffer(index)), info)
                return info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0
            } finally {
                encoder.releaseOutputBuffer(index, false)
            }
        }
        return false
    }

    private fun input(): Int {
        val deadline = SystemClock.elapsedRealtime() + 3000
        while (true) {
            drain(0)
            val index = encoder.dequeueInputBuffer(2000)
            if (index >= 0) return index
            check(SystemClock.elapsedRealtime() < deadline)
        }
    }

    fun append(pcm: ShortArray, count: Int, ptsUs: Long) {
        // Keep continuous sample timestamps through normal jitter. Recover from stalls
        // or dropped link frames without letting the sound drift away from the picture.
        val target = ptsUs * 48000 / 1_000_000
        if (samples > target + 4800) return
        if (target > samples + 4800) samples = target
        var offset = 0
        while (offset < count) {
            val index = input()
            val buffer = requireNotNull(encoder.getInputBuffer(index)).order(ByteOrder.nativeOrder())
            buffer.clear()
            val frames = minOf((count - offset) / 2, buffer.remaining() / 4, speech.size)
            check(frames > 0)
            val read = mic?.read(speech, 0, frames, AudioRecord.READ_NON_BLOCKING) ?: 0
            check(read >= 0)
            for (i in 0 until frames) {
                val voice = if (i < read) speech[i].toInt() else 0
                repeat(2) {
                    val game = pcm[offset++].toInt()
                    val value = if (mic == null) game else game * 3 / 4 + voice
                    buffer.putShort(value.coerceIn(-32768, 32767).toShort())
                }
            }
            encoder.queueInputBuffer(index, 0, frames * 4, samples * 1_000_000 / 48000, 0)
            samples += frames
        }
    }

    fun stop() {
        mic?.release()
        mic = null
        encoder.queueInputBuffer(input(), 0, 0, samples * 1_000_000 / 48000,
            MediaCodec.BUFFER_FLAG_END_OF_STREAM)
        val deadline = SystemClock.elapsedRealtime() + 5000
        while (!drain(10000)) check(SystemClock.elapsedRealtime() < deadline)
        requireNotNull(muxer).stop()
    }

    fun close() {
        runCatching { mic?.release() }
        runCatching { encoder.release() }
        runCatching { muxer?.release() }
        audio.delete()
    }

    // Interleave H.264 and AAC without decoding either stream.
    fun combine(video: File): File {
        val result = File.createTempFile("recording-", ".mp4", video.parentFile)
        val picture = MediaExtractor()
        val voice = MediaExtractor()
        var muxer: MediaMuxer? = null
        try {
            picture.setDataSource(video.path)
            voice.setDataSource(audio.path)
            val sink = MediaMuxer(result.path, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
            muxer = sink
            fun track(source: MediaExtractor): Int {
                source.selectTrack(0)
                check(source.sampleTime >= 0)
                return sink.addTrack(source.getTrackFormat(0))
            }
            val videoTrack = track(picture)
            val audioTrack = track(voice)
            sink.start()
            val buffer = ByteBuffer.allocateDirect(1024 * 1024)
            val info = MediaCodec.BufferInfo()
            while (picture.sampleTime >= 0 || voice.sampleTime >= 0) {
                val isVideo = voice.sampleTime < 0 ||
                    (picture.sampleTime >= 0 && picture.sampleTime <= voice.sampleTime)
                val source = if (isVideo) picture else voice
                buffer.clear()
                val count = source.readSampleData(buffer, 0)
                check(count >= 0)
                val sync = source.sampleFlags and MediaExtractor.SAMPLE_FLAG_SYNC != 0
                info.set(0, count, source.sampleTime, if (sync) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0)
                sink.writeSampleData(if (isVideo) videoTrack else audioTrack, buffer, info)
                source.advance()
            }
            sink.stop()
            return result
        } catch (e: Exception) {
            result.delete()
            throw e
        } finally {
            picture.release()
            voice.release()
            muxer?.release()
        }
    }
}
