package com.jdjy.rapidgba

import androidx.compose.runtime.*
import com.jdjy.controller.Controller
import com.jdjy.controller.WatchPads
import java.util.concurrent.atomic.AtomicInteger

@Composable
internal fun GameKeys(activity: HomeActivity, mask: AtomicInteger, pad: Controller, solo: Boolean,
                      onPress: (String,Boolean)->Unit) {
    val current by rememberUpdatedState(onPress)
    WatchPads(pad)
    DisposableEffect(activity,pad,solo) {
        pad.television = activity.television
        pad.singlePlayer = solo
        pad.output = { mask.set(it) }
        pad.shortcut = { name,down -> current(name,down) }
        activity.clearPad = pad::clear
        activity.joystick = { pad.motion(it); true }
        activity.gameInput = pad::key
        onDispose {
            activity.clearPad = null
            activity.joystick = null
            activity.gameInput = null
            pad.clear()
        }
    }
}
