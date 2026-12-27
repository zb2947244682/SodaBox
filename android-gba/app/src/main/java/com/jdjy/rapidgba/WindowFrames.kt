package com.jdjy.rapidgba

import android.graphics.Bitmap
import android.os.SystemClock
import android.os.Handler
import android.os.Looper
import android.view.PixelCopy
import android.view.Window
import androidx.compose.ui.unit.IntRect
import kotlin.math.roundToInt
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.withTimeout

/** Only the emulator window is copied. No MediaProjection or device-wide capture. */
internal class WindowFrames(private val window: Window, private val stretch: Boolean = false, private val zoom: Int = 0) {
    private val sourceWidth = window.decorView.width
    private val sourceHeight = window.decorView.height
    private val scale = 960f / maxOf(sourceWidth, sourceHeight)
    private fun dimension(px: Int) = (px * scale / 8).roundToInt().coerceIn(30, 120) * 8
    val width = dimension(sourceWidth)
    val height = dimension(sourceHeight)
    private val placement = ScreenPlacement(window.context, "gba", sourceHeight > sourceWidth)
    fun gameBounds(fit: Boolean): IntRect {
        val lcd = placement.place(lcdBounds(sourceWidth, sourceHeight, fit, stretch, zoom), sourceWidth, sourceHeight)
        fun x(px: Int) = (px * width.toFloat() / sourceWidth).roundToInt()
        fun y(px: Int) = (px * height.toFloat() / sourceHeight).roundToInt()
        return IntRect(x(lcd.left), y(lcd.top), x(lcd.right), y(lcd.bottom))
    }

    private val handler = Handler(Looper.getMainLooper())
    private val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
    private val pixels = IntArray(width * height)

    private var pending: CompletableDeferred<Int>? = null
    private var requestedAt = 0L
    private var stale = false

    fun discardPending() {
        stale = pending != null
    }

    private fun request(): CompletableDeferred<Int> {
        requestedAt = SystemClock.elapsedRealtime()
        val result = CompletableDeferred<Int>()
        handler.post {
            try {
                if (android.os.Build.VERSION.SDK_INT < 26) {
                    window.decorView.draw(android.graphics.Canvas(bitmap).apply {
                        scale(width.toFloat() / sourceWidth, height.toFloat() / sourceHeight)
                    })
                    result.complete(PixelCopy.SUCCESS)
                } else PixelCopy.request(window, bitmap, { result.complete(it) }, handler)
            } catch (e: Exception) {
                result.completeExceptionally(e)
            }
        }
        return result
    }

    // At most one copy is outstanding. After the first frame, slow copies skip
    // an encode opportunity instead of stalling emulation or building a queue.
    suspend fun capture(): IntArray? {
        val result = pending
        if (result != null && !result.isCompleted) {
            check(SystemClock.elapsedRealtime() - requestedAt < 2000)
            return null
        }
        if (stale) {
            pending = request()
            stale = false
            return null
        }
        val status = result?.await() ?: withTimeout(2000) { request().await() }
        check(status == PixelCopy.SUCCESS)
        bitmap.getPixels(pixels, 0, width, 0, 0, width, height)
        pending = request()
        return pixels
    }
}
