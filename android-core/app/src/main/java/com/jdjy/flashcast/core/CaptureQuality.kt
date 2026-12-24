package com.jdjy.flashcast.core

import android.media.MediaCodecInfo
import android.media.MediaCodecList

enum class CaptureResolution(val shortSide: Int, val label: String) {
    HD(720, "720P"), FULL_HD(1080, "1080P"), QHD(1440, "1440P"), NATIVE(Int.MAX_VALUE, "原生");

    companion object { val DEFAULT = FULL_HD }
}

enum class CaptureFrameRate(val fps: Int) {
    FPS_10(10), FPS_15(15), FPS_20(20), FPS_25(25), FPS_30(30);
    val label: String get() = "${fps}帧"
    companion object { val DEFAULT = FPS_30 }
}

enum class CaptureBitrate(val bps: Int) {
    LOW(1_500_000), MEDIUM(2_500_000), HIGH(4_000_000), ULTRA(6_000_000),
    DETAIL(8_000_000), MAX(10_000_000);

    val label: String get() = if (bps % 1_000_000 == 0) "${bps / 1_000_000} Mbps"
        else "${bps / 1_000_000.0} Mbps"
    val hint: String get() = when {
        bps < 6_000_000 -> "适合弱网或静态内容，高分辨率下细节会减少"
        bps <= 8_000_000 -> "适合日常投屏和 1080P 文本"
        else -> "适合运动画面或高分辨率投屏"
    }
    companion object { val DEFAULT = MEDIUM }
}

/** 只缩小不放大。原生优先保留全部像素，兼容档按 16 对齐。 */
fun fitToScreenAspect(
    shortSide: Int, screenWidth: Int, screenHeight: Int, alignment: Int = 16,
): Pair<Int, Int> {
    fun align(n: Int) = (n / alignment).coerceAtLeast(1) * alignment
    if (screenWidth <= 0 || screenHeight <= 0) return 720 to 1280
    val short = minOf(screenWidth, screenHeight)
    val scale = minOf(1.0, shortSide.toDouble() / short)
    return align((screenWidth * scale).toInt()) to align((screenHeight * scale).toInt())
}

internal data class VideoPlan(
    val width: Int, val height: Int, val fps: Int, val bps: Int, val codec: String?,
)

internal fun candidateSizes(resolution: CaptureResolution, width: Int, height: Int): List<Pair<Int, Int>> {
    val cap = minOf(resolution.shortSide, width, height)
    return listOf(cap, 1440, 1080, 720, 540).filter { it <= cap }.distinct().flatMap { side ->
        listOf(2, 16).map { fitToScreenAspect(side, width, height, it) }
    }.distinct()
}

/** 检查真实长宽组合和吞吐能力。厂商声明可用但配置失败时继续尝试兼容档。 */
internal object VideoCapabilities {
    private const val AVC = "video/avc"
    private val encoders by lazy {
        runCatching {
            MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos.mapNotNull { info ->
                if (!info.isEncoder || !info.supportedTypes.any { it.equals(AVC, true) }) return@mapNotNull null
                if (!info.isHardwareAccelerated) return@mapNotNull null
                runCatching {
                    val caps = info.getCapabilitiesForType(AVC)
                    if (MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface !in caps.colorFormats) return@runCatching null
                    caps.videoCapabilities?.let { info.name to it }
                }.getOrNull()
            }
        }.getOrDefault(emptyList())
    }

    fun plans(resolution: CaptureResolution, width: Int, height: Int, frameRate: CaptureFrameRate, bitrate: CaptureBitrate): List<VideoPlan> {
        val fps = frameRate.fps
        val bps = bitrate.bps
        val plans = mutableListOf<VideoPlan>()
        for ((w, h) in candidateSizes(resolution, width, height)) {
            for (rate in listOf(fps, 15).distinct().filter { it <= fps }) {
                for ((name, caps) in encoders) {
                    if (caps.bitrateRange.lower > bps) continue
                    if (runCatching { caps.areSizeAndRateSupported(w, h, rate.toDouble()) }.getOrDefault(false)) {
                        plans.add(VideoPlan(w, h, rate, caps.bitrateRange.clamp(bps), name))
                    }
                }
            }
        }
        val (w, h) = fitToScreenAspect(720, width, height)
        plans.add(VideoPlan(w, h, minOf(30, fps), minOf(6_000_000, bps), null))
        return plans.distinct()
    }
}
