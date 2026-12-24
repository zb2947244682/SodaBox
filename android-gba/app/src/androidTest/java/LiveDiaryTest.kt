package com.jdjy.rapidgba

import androidx.test.platform.app.InstrumentationRegistry
import com.jdjy.feedback.BatteryWriter
import com.jdjy.feedback.GbaNative
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder

// Private 3.48.0 release fixtures, not part of the APK. The timing runs use the original ROM.
class LiveDiaryTest {
    private val dir = InstrumentationRegistry.getInstrumentation().targetContext.cacheDir
    private val rom by lazy { dir.resolve("live.gba").readBytes() }
    private val keys = mapOf(40 to 1, 61 to 1, 117 to 8, 217 to 8, 407 to 1, 677 to 1, 717 to 1,
        1037 to 8, 1117 to 1, 1277 to 1, 1317 to 16, 1357 to 1, 1487 to 1)
    private val pixels = IntArray(38400)
    private val audio = ShortArray(4096)

    @Test fun save() {
        val original = dir.resolve("live.sav").readBytes()
        check(original[36].toInt() == 1 && rom.size == 0x1000000)
        val file = dir.resolve("live-restart.sav")
        file.writeBytes(original)
        val writer = BatteryWriter(original) { file.writeBytes(it) }
        val player = Engine.open(rom, original)
        val reference = Engine.open(rom, original)
        // Separate memory-only control for identifying effect 197 in the mix.
        val silent = Engine.open(rom.clone().apply { fill(0, 0x22c550, 0x22c550 + 5509) }, original)
        try {
            check(player != 0L && reference != 0L && silent != 0L)
            val image = IntArray(pixels.size)
            val samples = ShortArray(audio.size)
            var held = 0
            var longest = 0
            var previous = 0
            var settled = 0
            var first = -1
            var last = -1
            var audible = 0
            for (i in 0..1760) {
                val key = keys[i] ?: 0
                val n = Engine.frame(player, key, 1, pixels, audio)
                if (Engine.batteryDue(player, i % 120 == 0)) {
                    writer.offer { Engine.dump(player, false) }
                    if (i >= 1487 && i % 120 != 0) settled++
                }
                check(Engine.frame(reference, key, 1, image, samples) == n)
                check(pixels.contentEquals(image)) { "video frame $i" }
                check(java.util.Arrays.equals(audio, 0, n, samples, 0, n)) { "audio frame $i" }
                check(Engine.frame(silent, key, 1, image, samples) == n)
                if (i < 1487) continue
                check(n in 1000..2100) { "frame $i samples $n" }
                if (!java.util.Arrays.equals(audio, 0, n, samples, 0, n)) {
                    if (first < 0) first = i
                    last = i
                    audible++
                }
                val hash = pixels.contentHashCode()
                held = if (previous == hash) held + 1 else 1
                longest = maxOf(longest, held)
                previous = hash
            }
            val saved = writer.flush(Engine.dump(player, false))
            check(file.readBytes().contentEquals(saved))
            check(saved.contentEquals(Engine.dump(reference, false)))
            check(saved.contentEquals(Engine.dump(silent, false)))
            check(saved.size == 131072 && saved[32].toInt() == 3 && saved[36].toInt() == 0)
            check(saved.copyOfRange(65536, 131072).contentEquals(original.copyOfRange(65536, 131072)))
            dir.resolve("diary-result.txt").writeText(
                "frames=1761 held=$longest chime=$first-$last audible=$audible settled=$settled"
            )
            check(audible >= 28 && last - first + 1 == audible && settled > 0)
        } finally {
            Engine.close(silent)
            Engine.close(reference)
            Engine.close(player)
        }
        val h = Engine.open(rom, file.readBytes())
        check(h != 0L)
        try {
            for (i in 0..1010) Engine.frame(h, keys[i] ?: 0, 1, pixels, audio)
            val memory = ByteBuffer.wrap(GbaNative.ram(h)!!).order(ByteOrder.LITTLE_ENDIAN)
            check(memory.getInt(0x39094) == 0x02004e0c)
        } finally { Engine.close(h) }
    }
}
