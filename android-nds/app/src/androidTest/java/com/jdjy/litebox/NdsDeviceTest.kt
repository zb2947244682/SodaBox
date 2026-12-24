package com.jdjy.litebox

import android.graphics.Bitmap
import android.os.ParcelFileDescriptor
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import org.junit.Test
import org.junit.Assume.assumeTrue

class NdsDeviceTest {
    @Test fun playCartridge() {
        val ctx = InstrumentationRegistry.getInstrumentation().targetContext
        val file = File(ctx.cacheDir, "test.nds")
        assumeTrue(file.isFile)
        val gba = File(ctx.cacheDir, "slot.gba").takeIf { it.isFile }?.readBytes()
        fun open() = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY).use {
            DsCore.open(it.fd, it.statSize, byteArrayOf(), gba).also { h -> check(h != 0L) }
        }
        var h = open()
        val pixels = IntArray(256 * 384)
        val audio = ShortArray(4096)
        var sound = false
        var frames = 0
        fun step(keys: Int = 0, touch: Int = -1) {
            val n = DsCore.frame(h, keys, touch, 1, pixels, audio)
            check(n >= 0)
            sound = sound || (0 until n).any { audio[it].toInt() != 0 }
            frames++
        }
        fun capture() {
            val b = Bitmap.createBitmap(256, 384, Bitmap.Config.ARGB_8888)
            b.setHasAlpha(false)
            b.setPixels(pixels, 0, 256, 0, 0, 256, 384)
            File(ctx.cacheDir, "frame-$frames.png").outputStream().use {
                b.compress(Bitmap.CompressFormat.PNG, 100, it)
            }
            b.recycle()
        }
        try {
            val inputs = InstrumentationRegistry.getArguments().getString("controls")
            if (inputs != null) {
                val start = File(ctx.cacheDir, "resume.bin")
                if (start.isFile && !inputs.startsWith("new")) check(DsCore.restore(h, start.readBytes()))
                for (command in inputs.split(",")) {
                    if (command == "new") continue
                    val pieces = command.split("-").map { it.toInt() }
                    repeat(pieces.getOrElse(2) { 1 }) {
                        repeat(pieces[1]) { step(pieces[0], pieces.getOrElse(3){ -1 }) }
                        if (pieces.size >= 3) repeat(10) { step() }
                    }
                }
                frames = 99999
                capture()
                DsCore.dump(h,false)?.let { File(ctx.cacheDir,"battery.sav").writeBytes(it) }
                start.writeBytes(requireNotNull(DsCore.dump(h, true)))
                return
            }
            repeat(6) { repeat(90) { step() }; capture() }
            check(pixels.distinct().size > 8)
            val state = requireNotNull(DsCore.dump(h, true))
            repeat(4) { step(1) }
            repeat(90) { step() }
            capture()
            repeat(8) { step(touch = 96 * 256 + 128) }
            repeat(90) { step() }
            capture()
            repeat(3) {
                repeat(6) { step(touch = 159 * 256 + 125) }
                repeat(75) { step() }
                capture()
            }
            DsCore.close(h)
            h = 0L
            h = open()
            check(DsCore.restore(h, state))
            step()
            capture()
            check(sound)
        } finally { if (h != 0L) DsCore.close(h) }
    }
}
