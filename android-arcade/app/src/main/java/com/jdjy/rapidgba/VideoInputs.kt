package com.jdjy.rapidgba

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Typeface
import androidx.compose.ui.unit.IntRect
import kotlin.math.roundToInt

/** Draw active inputs into the encoded frame only. */
internal class VideoInputs(private val width: Int, private val height: Int) {
    private val pixels by lazy { IntArray(width * height) }
    private val panel by lazy { Bitmap.createBitmap(width, (width + 7) / 8, Bitmap.Config.ARGB_8888) }
    private val canvas by lazy { Canvas(panel) }
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.DEFAULT_BOLD
        textAlign = Paint.Align.CENTER
    }
    private var buttons = 0
    private var rapid = 0
    private var pending = 0

    fun observe(mask: Int, turbo: Int) {
        // Retain a brief press between encoded frames, without joining unrelated taps.
        if (mask and buttons.inv() != 0) pending = mask
        buttons = mask
        rapid = turbo
    }

    private val labels = arrayOf("A", "B", "SEL", "STA", "→", "←", "↑", "↓", "R", "L")

    fun render(game: IntArray, window: IntArray?, lcd: IntRect): IntArray? {
        val active = (if (buttons != 0) buttons else pending) and 1023
        pending = 0
        if (active == 0) return window
        val output = window ?: pixels
        if (window == null) {
            for (y in 0 until 160) {
                var pos = y * 2 * width
                for (x in 0 until 240) {
                    val color = game[y * 240 + x]
                    output[pos++] = color
                    output[pos++] = color
                }
                output.copyInto(output, pos, pos - width, pos)
            }
        }
        val inset = (lcd.width * .014f).roundToInt()
        val size = minOf((lcd.width * .058f).roundToInt(), lcd.height - 2 * inset, panel.height)
        if (size < 1) return output
        val step = size + size / 8
        val w = step * active.countOneBits()
        val offset = (lcd.bottom - size - inset) * width + lcd.left + inset
        panel.setPixels(output, offset, width, 0, 0, w, size)
        var x = size / 2f
        for (i in labels.indices) {
            val bit = 1 shl i
            if (active and bit == 0) continue
            paint.color = 0xdebd1838.toInt()
            canvas.drawCircle(x, size / 2f, size / 2f, paint)
            paint.color = 0xffffffff.toInt()
            paint.textSize = size * if (labels[i].length == 1) .62f else .38f
            canvas.drawText(labels[i], x, (size - paint.ascent() - paint.descent()) / 2, paint)
            if (rapid and bit != 0) {
                paint.color = 0xffffd477.toInt()
                canvas.drawCircle(x + size * .34f, size * .16f, size * .1f, paint)
            }
            x += step
        }
        panel.getPixels(output, offset, width, 0, 0, w, size)
        return output
    }
}
