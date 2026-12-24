package com.jdjy.feedback

import java.util.concurrent.FutureTask
import kotlin.coroutines.EmptyCoroutineContext
import kotlinx.coroutines.Dispatchers

internal const val AUTO_SLOT = -1
internal const val AUTO_SAVE_KEY = "gbaSaveOnLeave"

// Only the emulation loop calls these methods. The worker owns an immutable JNI dump,
// never a native handle. A slow provider cannot build up a queue of obsolete saves.
internal class BatteryWriter(initial: ByteArray, private val write: (ByteArray) -> Unit) {
    private var committed = initial
    private var pending: FutureTask<ByteArray>? = null

    private fun drain() {
        val task = pending ?: return
        try {
            committed = task.get()
        } catch (_: java.util.concurrent.ExecutionException) {
            // Force a rewrite even if the game reverted to the previously committed bytes.
            committed = byteArrayOf()
        } finally {
            pending = null
        }
    }

    fun offer(snapshot: () -> ByteArray?) {
        if (pending?.isDone == false) return
        drain()
        val bytes = snapshot() ?: return
        if (bytes.contentEquals(committed)) return
        val task = FutureTask { write(bytes); bytes }
        pending = task
        Dispatchers.IO.dispatch(EmptyCoroutineContext, task)
    }

    // Even a cancelled game session must finish its write before another session opens.
    fun flush(bytes: ByteArray?, force: Boolean = false): ByteArray {
        drain()
        if (bytes != null && (force || !bytes.contentEquals(committed))) {
            write(bytes)
            committed = bytes
        }
        return committed
    }
}

internal class LeaveSave(private val enabled: Boolean, private val write: () -> Unit) {
    private var background = false
    private var dirty = false

    fun changed() { dirty = true }

    fun visibility(stopped: Boolean) {
        if (background == stopped) return
        background = stopped
        if (stopped) save()
    }

    fun save() {
        if (!enabled || !dirty) return
        write()
        dirty = false
    }
}

internal const val CONTINUE_KEY = "gbaContinueOnLaunch"
internal const val ACTIVE_ROM = "gbaActiveRom"

internal fun android.content.SharedPreferences.activeGame(): android.net.Uri? {
    if (!getBoolean(CONTINUE_KEY, false)) return null
    val uri = getString(ACTIVE_ROM, null) ?: return null
    if (uri != getString("lastRomUri", null)) return null
    return android.net.Uri.parse(uri)
}
