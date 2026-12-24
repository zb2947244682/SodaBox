package com.jdjy.feedback

import android.graphics.Bitmap
import android.os.Handler
import android.os.Looper
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.withTimeoutOrNull
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

// One producer (the GBA loop), one consumer (the UI). Each session owns its own
// mailbox so a delayed callback cannot replace the next game's first frame.
internal class GbaDisplay {
    private val main = Handler(Looper.getMainLooper())
    private val lock = Any()
    private var pending: Bitmap? = null
    private var spare: Bitmap? = null
    var screen by mutableStateOf<Bitmap?>(null)
        private set

    private val drawn = CompletableDeferred<Unit>()

    fun draw(): Bitmap? {
        if (!drawn.isCompleted) drawn.complete(Unit)
        return screen
    }

    // Do not advance gameplay behind the initial shell layout. A hidden or
    // interrupted window must still let the loop handle lifecycle events.
    suspend fun awaitFirstDraw() {
        withTimeoutOrNull(2500L) { drawn.await() }
    }

    private val present = Runnable {
        synchronized(lock) {
            spare = screen
            screen = pending
            pending = null
        }
    }

    fun submit(pixels: IntArray, scale: Int) {
        val width = 240 * scale
        val height = 160 * scale
        val recycled = synchronized(lock) { spare.also { spare = null } }
        val frame = recycled?.takeIf { it.width == width }
            ?: Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        frame.setPixels(pixels, 0, width, 0, 0, width, height)
        // Replace a late frame instead of queuing work or suspending audio.
        val post = synchronized(lock) {
            val stale = pending
            pending = frame
            if (stale != null) spare = stale
            stale == null
        }
        if (post) main.post(present)
    }
}
