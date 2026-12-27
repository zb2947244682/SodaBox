package com.jdjy.feedback

import android.content.SharedPreferences
import androidx.compose.runtime.*
import org.json.JSONArray
import org.json.JSONObject

internal data class KeyMacro(val name: String, val keys: List<Int>, val loop: Boolean = false,
    val visible: Boolean = true, val x: Float = .5f, val y: Float = .42f,
    val wideX: Float = .5f, val wideY: Float = .12f, val uid: String = java.util.UUID.randomUUID().toString())

internal class MacroTrack(private val buttonMask:Int=4095) {
    var scope = ""
        internal set
    private val recording = ArrayList<Int>()
    var capturing by mutableStateOf(false)
        private set
    var playing by mutableIntStateOf(-1)
        private set
    private var cursor = 0
    var draft by mutableStateOf<List<Int>?>(null)
    var items by mutableStateOf(emptyList<KeyMacro>())
        private set

    @Synchronized fun replace(next: List<KeyMacro>) {
        stop()
        items = next
    }

    @Synchronized fun capture() {
        stop()
        recording.clear()
        draft = null
        capturing = true
    }

    @Synchronized fun trigger(index: Int) {
        if (capturing) return
        playing = if (index == playing || index !in items.indices) -1 else index
        cursor = 0
    }

    @Synchronized fun stop() {
        playing = -1
        if (capturing) {
            capturing = false
            draft = recording.toList()
            recording.clear()
        }
    }

    @Synchronized fun sample(buttons: Int): Int {
        if (capturing) {
            // Ignore the time spent reaching for the first key. Keep releases and pauses.
            if (buttons != 0 || recording.isNotEmpty()) recording += buttons and buttonMask
            if (recording.size >= 1800) stop()
        }
        val macro = items.getOrNull(playing) ?: return buttons
        val result = buttons or macro.keys[cursor++]
        if (cursor == macro.keys.size) {
            cursor = 0
            if (!macro.loop) playing = -1
        }
        return result
    }
}

internal class Macros(private val prefs: SharedPreferences, private val buttonMask:Int=4095) {
    val track = MacroTrack(buttonMask)
    private var key = ""

    fun load(id: String) {
        key = "macro-$id"
        track.scope = id
        val rows = JSONArray(prefs.getString(key, "[]"))
        track.replace((0 until minOf(rows.length(), 12)).map { i ->
            val row = rows.getJSONObject(i)
            val frames = row.getJSONArray("keys")
            require(frames.length() in 1..1800)
            KeyMacro(row.getString("name"), List(frames.length()) { frames.getInt(it) and buttonMask },
                row.getBoolean("loop"), row.getBoolean("visible"), row.getDouble("x").toFloat(),
                row.getDouble("y").toFloat(), row.getDouble("wideX").toFloat(), row.getDouble("wideY").toFloat(),
                row.optString("uid", "$id.$i"))
        })
    }

    fun save(next: List<KeyMacro>) {
        require(next.size <= 12)
        val rows = JSONArray()
        next.forEach {
            rows.put(JSONObject().put("uid", it.uid).put("name", it.name).put("keys", JSONArray(it.keys))
                .put("loop", it.loop).put("visible", it.visible)
                .put("x", it.x.toDouble()).put("y", it.y.toDouble())
                .put("wideX", it.wideX.toDouble()).put("wideY", it.wideY.toDouble()))
        }
        prefs.edit().putString(key, rows.toString()).apply()
        track.replace(next)
    }
}

internal data class MacroDock(val top: Int, val height: Int) {
    val bottom get() = (top + height).toFloat()
}

internal fun macroDock(hinge: Float, radius: Float, height: Int, density: Float): MacroDock {
    val top = kotlin.math.ceil(hinge + radius + 4 * density).toInt()
    return MacroDock(top, minOf(44 * density, (height - top) * .19f).toInt().coerceAtLeast(1))
}
