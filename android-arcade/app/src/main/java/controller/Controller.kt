package com.jdjy.controller

import android.content.Context
import android.view.InputEvent
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.compose.runtime.*
import com.jdjy.feedback.MacroTrack
import org.json.JSONArray
import org.json.JSONObject
import java.util.UUID

internal data class Step(val mask: Int, val frames: Int)
internal data class Combo(val name: String, val steps: List<Step>, val hold: Boolean,
                          val id: String = "combo."+UUID.randomUUID())

// One sequence per physical input. Step durations advance only with emulated input samples.
internal class Sequences {
    private class Run(val combo: Combo, var step: Int = 0, var elapsed: Int = 0)
    private val runs = mutableMapOf<Any,Run>()
    @Synchronized fun press(source: Any, combo: Combo) { runs[source] = Run(combo) }
    @Synchronized fun release(source: Any) {
        if (runs[source]?.combo?.hold == true) runs.remove(source)
    }
    @Synchronized fun clear() = runs.clear()
    @Synchronized fun sample(): Int {
        if (runs.isEmpty()) return 0
        var result = 0
        val iterator = runs.values.iterator()
        while (iterator.hasNext()) {
            val run = iterator.next()
            val steps = run.combo.steps
            val current = steps[run.step]
            result = result or current.mask
            if (run.combo.hold && run.step == steps.lastIndex) continue
            if (++run.elapsed >= current.frames) {
                run.elapsed = 0
                if (++run.step == steps.size) iterator.remove()
            }
        }
        return result
    }
}

internal const val keyboard = "keyboard"
internal fun InputDevice.pad() = supportsSource(InputDevice.SOURCE_GAMEPAD) || supportsSource(InputDevice.SOURCE_JOYSTICK)
internal fun InputDevice.identity() = "pad:$vendorId:$productId:$descriptor"
internal fun KeyEvent.profileId() = if (device?.pad() == true || isFromSource(InputDevice.SOURCE_GAMEPAD) ||
    KeyEvent.isGamepadButton(keyCode)) device?.identity() ?: "pad:unknown" else keyboard

internal fun controlLabel(code: Int): String = when {
    code in -8..-1 -> com.jdjy.feedback.uiText(if(code >= -4) "左摇杆" else "右摇杆") + " " + "←→↑↓"[(-code-1)%4]
    code < 0 -> MotionEvent.axisToString((-code-100)/2).removePrefix("AXIS_") + if(code%2==0) " −" else " +"
    else -> KeyEvent.keyCodeToString(code).removePrefix("KEYCODE_").removePrefix("BUTTON_")
}

internal fun axes(e: MotionEvent): Set<Int> = buildSet {
    fun axis(id: Int, minus: Int, plus: Int) {
        val value = e.getAxisValue(id)
        if (value < -.55f) add(minus)
        if (value > .55f) add(plus)
    }
    axis(MotionEvent.AXIS_X,-1,-2)
    axis(MotionEvent.AXIS_Y,-3,-4)
    axis(MotionEvent.AXIS_Z,-5,-6)
    axis(MotionEvent.AXIS_RZ,-7,-8)
    axis(MotionEvent.AXIS_HAT_X,KeyEvent.KEYCODE_DPAD_LEFT,KeyEvent.KEYCODE_DPAD_RIGHT)
    axis(MotionEvent.AXIS_HAT_Y,KeyEvent.KEYCODE_DPAD_UP,KeyEvent.KEYCODE_DPAD_DOWN)
    if (maxOf(e.getAxisValue(MotionEvent.AXIS_LTRIGGER),e.getAxisValue(MotionEvent.AXIS_BRAKE))>.5f) add(KeyEvent.KEYCODE_BUTTON_L2)
    if (maxOf(e.getAxisValue(MotionEvent.AXIS_RTRIGGER),e.getAxisValue(MotionEvent.AXIS_GAS))>.5f) add(KeyEvent.KEYCODE_BUTTON_R2)
    for (id in listOf(MotionEvent.AXIS_RX,MotionEvent.AXIS_RY,MotionEvent.AXIS_RUDDER,MotionEvent.AXIS_THROTTLE))
        axis(id,-100-2*id,-101-2*id)
}

internal val shortcuts = listOf("快读","快存","切换槽位","倍速","菜单","A 连发","B 连发")
internal fun reserved(code: Int) = code in listOf(KeyEvent.KEYCODE_BACK,KeyEvent.KEYCODE_POWER,
    KeyEvent.KEYCODE_HOME,KeyEvent.KEYCODE_VOLUME_UP,KeyEvent.KEYCODE_VOLUME_DOWN,KeyEvent.KEYCODE_UNKNOWN)

internal class Controller(context: Context, val layout: PadLayout, val track: MacroTrack, val streaming: Boolean = false) {
    val system = layout.id
    val game = layout.buttons
    // The receiver lives in :screen. Never write local-player preferences across processes.
    private val local = context.getSharedPreferences("input.$system",0)
    private val prefs = if (streaming) context.getSharedPreferences("stream.input.$system",0) else local
    private val profiles = mutableMapOf<String,Map<Int,String>>()
    private val legacy = context.getSharedPreferences(layout.legacyPrefs,0)
    var combos by mutableStateOf(readCombos())
        private set
    var revision by mutableIntStateOf(0)
        private set
    val sequences = Sequences()

    private fun readCombos() = runCatching {
        val array = JSONArray(prefs.getString("combos","[]"))
        List(array.length()) { i ->
            val row = array.getJSONObject(i)
            val steps = row.getJSONArray("steps")
            require(steps.length() in 1..60)
            Combo(row.getString("name"), List(steps.length()) { j ->
                val step = steps.getJSONArray(j)
                Step(step.getInt(0) and layout.gameMask,step.getInt(1).coerceIn(1,600))
            },row.getBoolean("hold"),row.getString("id"))
        }
    }.getOrDefault(emptyList())

    fun store(list: List<Combo>) {
        require(list.all { combo -> combo.steps.size in 1..60 && combo.steps.all {
            it.frames in 1..600 && (it.mask and layout.gameMask) == it.mask
        } })
        val rows = JSONArray()
        for (c in list) {
            val steps = JSONArray()
            for (s in c.steps) steps.put(JSONArray().put(s.mask).put(s.frames))
            rows.put(JSONObject().put("name",c.name).put("id",c.id).put("hold",c.hold).put("steps",steps))
        }
        prefs.edit().putString("combos",rows.toString()).apply()
        val deleted = combos.map { it.id }.toSet() - list.map { it.id }.toSet()
        if(deleted.isNotEmpty()) for(id in prefs.all.keys.filter { it == keyboard || it.startsWith("pad:") }) {
            val map = stored(id)
            if(map.values.any { it in deleted }) save(id,map.filterValues { it !in deleted })
        }
        combos = list
        sequences.clear()
    }

    fun defaults(id: String) = layout.defaults(id == keyboard)

    private fun stored(id: String): Map<Int,String> = profiles.getOrPut(id) {
        val raw = prefs.getString(id,null) ?: if (streaming && !id.startsWith("rom.")) local.getString(id,null) else null
        if (raw == null) when {
            id.startsWith("rom.") -> emptyMap()
            id == keyboard -> layout.readKeyboard(legacy)
            else -> defaults(id)
        } else runCatching {
            val obj = JSONObject(raw)
            obj.keys().asSequence().associate { it.toInt() to obj.getString(it) }
        }.getOrElse { if(id.startsWith("rom.")) emptyMap() else defaults(id) }
    }

    private fun macroKey(id: String) = "rom.${track.scope}.$id"
    fun bindings(id: String): Map<Int,String> {
        val base = stored(id)
        if (streaming) return base.filterValues { it in game || it=="菜单" && (!television || allowMenu) }
        val overrides = stored(macroKey(id))
        return if (overrides.isEmpty()) base else base + overrides.filterValues { action ->
            track.items.any { "macro."+it.uid == action }
        }
    }

    fun bind(id: String, code: Int, action: String?) {
        val key = macroKey(id)
        val macro = action?.startsWith("macro.") == true
        if (macro) save(key,stored(key) + (code to requireNotNull(action)))
        else {
            val previous = code in stored(key)
            if (previous) save(key,stored(key)-code)
            if (action!=null) save(id,stored(id)+(code to action))
            else if(!previous) save(id,stored(id)-code)
        }
    }

    fun reset(id: String) {
        save(macroKey(id),emptyMap())
        save(id,defaults(id))
    }

    private fun save(id: String, bindings: Map<Int,String>) {
        val obj = JSONObject()
        bindings.forEach { (code,name) -> obj.put(code.toString(),name) }
        prefs.edit().putString(id,obj.toString()).apply()
        profiles[id] = bindings.toMap()
        revision++
        clear()
    }

    private data class Source(val device: Int, val code: Int, val analog: Boolean)
    private val held = mutableMapOf<Source,String>()
    private var padMacro: String? = null
    private val analog = mutableMapOf<Int,Set<Int>>()
    var output: (Int)->Unit = {}
    var shortcut: (String,Boolean)->Unit = {_,_->}
    var singlePlayer = true
    var television = false
    internal val allowMenu = (context as? android.app.Activity)?.padUiBlocked() == false

    private fun publish() {
        var mask = 0
        for (action in held.values) {
            val i = game.indexOf(action)
            mask = mask or when {
                i>=0 -> layout.bit(i)
                action=="倍速" && layout.gameMask < 4096 -> 4096
                action=="A 连发" -> 65536
                action=="B 连发" -> 131072
                else -> 0
            }
        }
        output(mask)
    }
    fun clear() {
        if (padMacro != null && track.items.getOrNull(track.playing)?.uid == padMacro) track.stop()
        padMacro = null
        val speeding = "倍速" in held.values
        held.clear()
        analog.clear()
        sequences.clear()
        publish()
        if (speeding) shortcut("倍速",false)
    }
    // D-pad events from a real controller can have SOURCE_DPAD, just like a TV remote.
    fun accepts(event: InputEvent) = !television || event.device?.let { !it.isVirtual && it.pad() } == true
    fun key(e: KeyEvent): Boolean {
        if (!accepts(e)) return false
        if (reserved(e.keyCode) || e.action !in KeyEvent.ACTION_DOWN..KeyEvent.ACTION_UP) return false
        return dispatch(e.profileId(),e.deviceId,e.keyCode,e.action==KeyEvent.ACTION_DOWN,false,e.isShiftPressed,e.repeatCount>0)
    }
    fun motion(e: MotionEvent) {
        if (!accepts(e)) return
        val id = e.device?.identity() ?: "pad:unknown"
        val next = axes(e)
        val old = analog.put(e.deviceId,next).orEmpty()
        for (code in old-next) dispatch(id,e.deviceId,code,false,true)
        for (code in next-old) dispatch(id,e.deviceId,code,true,true)
    }
    fun dispatch(id: String, device: Int, code: Int, down: Boolean, axis: Boolean=false,
                 shift: Boolean=false, repeat: Boolean=false): Boolean {
        if (television && id==keyboard) return false
        val source = Source(device,code,axis)
        if (!down) {
            val released = held.remove(source) ?: return false
            if (released !in held.values) {
                sequences.release(released)
                if (released=="倍速") shortcut(released,false)
            }
            publish()
            return true
        }
        if (source in held) return true
        if (repeat) return false
        val map = bindings(id)
        val macro = track.items.indexOfFirst { map[code]=="macro."+it.uid }
        val action = map[code] ?: return false
        if (television && !allowMenu && action=="菜单") return false
        val name = when {
            shift && action=="快读" && id==keyboard -> "快存"
            shift && action=="倍速" && id==keyboard && layout.shiftSpeedLock -> "锁定"
            else -> action
        }
        if (!singlePlayer && name !in game && name!="菜单") return false
        val first = name !in held.values
        held[source] = name
        publish()
        if(first) when {
            macro >= 0 -> {
                track.trigger(macro)
                padMacro = track.items.getOrNull(track.playing)?.uid
            }
            name.startsWith("combo.") -> combos.find { it.id==name }?.let { sequences.press(name,it) }
            name in shortcuts || name=="锁定" -> shortcut(name,true)
        }
        return true
    }
}
