package com.jdjy.litebox

import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assume.assumeTrue
import org.junit.Test

class BiliShareTest {
    private val share = "【光明之魂 2 HD2D （原版增强）技术性演示-哔哩哔哩】 https\\://bili2233.cn/FohwajL"

    @Test
    fun extract() {
        check(shareTarget(share) == "https://bili2233.cn/FohwajL")
        check(shareTarget("【分享】\nb23.tv/AbC123。") == "https://b23.tv/AbC123")
        check(
            shareTarget("【分享】https://www.bilibili.com/video/av42?p=2 复制") ==
                "https://www.bilibili.com/video/av42?p=2"
        )
        check(shareTarget("BV1anCiz2EMW") == "BV1anCiz2EMW")
        check(shareTarget("av42") == "av42")
    }

    @Test
    fun redirects() {
        val result =
            expandShare(share) {
                when (it) {
                    "https://bili2233.cn/FohwajL" -> "//b23.tv/xyz"
                    "https://b23.tv/xyz" -> "https://www.bilibili.com/video/av42?p=2"
                    else -> error("Unexpected link")
                }
            }
        check(result.endsWith("av42?p=2"))
        check(
            runCatching { expandShare(share) { "https://bili2233.cn.invalid/video/av1" } }.isFailure
        )
        var calls = 0
        check(
            runCatching {
                    expandShare(share) {
                        calls++
                        it
                    }
                }
                .isFailure
        )
        check(calls == 4)
    }

    @Test
    fun liveShare() {
        assumeTrue(InstrumentationRegistry.getArguments().getString("shareTest") == "true")
        val video = parseVideo(share)
        check(video.parts[video.index].bv == "BV1anCiz2EMW")
        check(video.title.startsWith("光明之魂 2 HD2D"))
        val tracks = streams(video.parts[video.index])
        check(video.parts.size == 3 && tracks.videos.isNotEmpty())
        val selected = listOfNotNull(tracks.videos.minBy { it.bandwidth }, tracks.audio)
        val dir = InstrumentationRegistry.getInstrumentation().targetContext.cacheDir
        val files = List(selected.size + 1) { java.io.File.createTempFile("share", ".mp4", dir) }
        try {
            kotlinx.coroutines.runBlocking {
                selected.forEachIndexed { i, track -> fetch(track, files[i]) { _, _ -> } }
                mux(files.dropLast(1), files.last())
            }
            val media = android.media.MediaExtractor()
            try {
                media.setDataSource(files.last().path)
                check(media.trackCount == selected.size)
                check(media.getTrackFormat(0).getString("mime")!!.startsWith("video/"))
            } finally {
                media.release()
            }
        } finally {
            files.forEach { it.delete() }
        }
    }
}
