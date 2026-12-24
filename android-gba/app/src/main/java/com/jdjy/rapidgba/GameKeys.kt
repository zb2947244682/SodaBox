package com.jdjy.rapidgba

import android.view.KeyEvent
import android.view.MotionEvent
import android.hardware.input.InputManager
import androidx.compose.runtime.*
import com.zui.compose.ZuiWrap
import java.util.concurrent.atomic.AtomicInteger

private val defaults =
    linkedMapOf(
        "A" to KeyEvent.KEYCODE_BUTTON_A,
        "B" to KeyEvent.KEYCODE_BUTTON_B,
        "Select" to KeyEvent.KEYCODE_BUTTON_SELECT,
        "Start" to KeyEvent.KEYCODE_BUTTON_START,
        "右" to KeyEvent.KEYCODE_DPAD_RIGHT,
        "左" to KeyEvent.KEYCODE_DPAD_LEFT,
        "上" to KeyEvent.KEYCODE_DPAD_UP,
        "下" to KeyEvent.KEYCODE_DPAD_DOWN,
        "R" to KeyEvent.KEYCODE_BUTTON_R1,
        "L" to KeyEvent.KEYCODE_BUTTON_L1,
        "倍速" to KeyEvent.KEYCODE_3,
        "快读" to KeyEvent.KEYCODE_F6,
        "快存" to KeyEvent.KEYCODE_F5,
        "菜单" to KeyEvent.KEYCODE_BUTTON_MODE,
    )

@Composable
internal fun GameKeys(
    activity: HomeActivity,
    mask: AtomicInteger,
    paused: Boolean,
    configure: Boolean,
    onPress: (String, Boolean) -> Unit,
) {
    val prefs = remember { activity.getSharedPreferences("hardware", 0) }
    var pending by remember(configure) { mutableStateOf("") }
    var bindings by remember {
        mutableStateOf(defaults.mapValues { prefs.getInt(it.key, it.value) })
    }
    val callback by rememberUpdatedState(onPress)
    val pressed = remember { mutableSetOf<Int>() }
    DisposableEffect(activity, paused, configure) {
        var axes = 0
        fun update() = mask.set(pressed.fold(axes) { v, i -> v or (1 shl i) })
        val devices = activity.getSystemService(InputManager::class.java)
        val listener = object : InputManager.InputDeviceListener {
            override fun onInputDeviceAdded(id: Int) {}
            override fun onInputDeviceChanged(id: Int) {}
            override fun onInputDeviceRemoved(id: Int) { activity.clearPad?.invoke() }
        }
        activity.clearPad = {
            axes = 0
            pressed.clear()
            update()
            callback("倍速", false)
        }
        devices?.registerInputDeviceListener(listener, null)
        if (!paused && !configure) activity.joystick = { event ->
            fun axis(hat: Int, stick: Int): Float =
                event.getAxisValue(hat).takeIf { it != 0f } ?: event.getAxisValue(stick)
            val x = axis(MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_X)
            val y = axis(MotionEvent.AXIS_HAT_Y, MotionEvent.AXIS_Y)
            axes = (if (x > .5f) 16 else if (x < -.5f) 32 else 0) or
                (if (y > .5f) 128 else if (y < -.5f) 64 else 0)
            update()
        }
        activity.gameInput = handle@{ e ->
            val code = e.keyCode
            if (
                code in
                    listOf(
                        KeyEvent.KEYCODE_BACK,
                        KeyEvent.KEYCODE_VOLUME_DOWN,
                        KeyEvent.KEYCODE_VOLUME_UP,
                        KeyEvent.KEYCODE_POWER,
                    )
            )
                return@handle false
            val down = e.action == KeyEvent.ACTION_DOWN
            val name = bindings.entries.firstOrNull { it.value == code }?.key ?: when {
                !activity.television -> null
                code == KeyEvent.KEYCODE_DPAD_CENTER || code == KeyEvent.KEYCODE_ENTER -> "A"
                code == KeyEvent.KEYCODE_MENU -> "菜单"
                code == KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> "Start"
                code == KeyEvent.KEYCODE_MEDIA_REWIND -> "Select"
                code == KeyEvent.KEYCODE_MEDIA_FAST_FORWARD -> "B"
                code == KeyEvent.KEYCODE_BUTTON_X -> "快存"
                code == KeyEvent.KEYCODE_BUTTON_Y -> "快读"
                else -> null
            }
            if (configure && pending.isNotEmpty()) {
                if (down && e.repeatCount == 0) {
                    val next = bindings.toMutableMap()
                    if (name != null) next[name] = next.getValue(pending)
                    next[pending] = code
                    prefs.edit().apply { next.forEach { (k, v) -> putInt(k, v) } }.apply()
                    bindings = next
                    pending = ""
                }
                return@handle true
            }
            if (name == null || (paused && (configure || name != "菜单"))) return@handle false
            if (e.repeatCount == 0) {
                val index = defaults.keys.indexOf(name)
                if (index < 10) {
                    if (down) pressed.add(index) else pressed.remove(index)
                    update()
                } else
                    callback(
                        if (e.isShiftPressed && name == "快读") "快存"
                        else if (e.isShiftPressed && name == "倍速") "锁定" else name,
                        down,
                    )
            }
            true
        }
        onDispose {
            devices?.unregisterInputDeviceListener(listener)
            activity.clearPad = null
            activity.joystick = null
            activity.gameInput = null
            pressed.clear()
            mask.set(0)
            callback("倍速", false)
        }
    }
    if (configure) {
        Label(if (pending == "") "选择操作，再按下手柄或键盘上的按键。冲突时交换绑定。" else "等待按键 · " + pending, 14, accent)
        ZuiWrap {
            bindings.forEach { (name, code) ->
                ConsoleAction(
                    name +
                        " · " +
                        KeyEvent.keyCodeToString(code)
                            .removePrefix("KEYCODE_")
                            .removePrefix("BUTTON_"),
                    pending == name,
                ) {
                    pending = name
                }
            }
            ConsoleAction("还原默认") {
                prefs.edit().clear().apply()
                bindings = defaults
                pending = ""
            }
        }
    }
}
