package com.jdjy.controller

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.view.*
import androidx.activity.compose.LocalActivity
import androidx.compose.runtime.*
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.window.DialogWindowProvider
import com.jdjy.rapidgba.HomeActivity

internal const val PAD_NAV = "tvPadNavigation"
internal fun Context.padNavigation() = getSharedPreferences("library",0).getBoolean(PAD_NAV,false)

// Other players run in separate processes. Pass the current setting on every launch.
internal fun Intent.tvInput(context:Context, tv:Boolean) =
    putExtra("television",tv).putExtra(PAD_NAV,tv && context.padNavigation())

internal fun Activity.padUiBlocked():Boolean =
    if (this is HomeActivity) television && !padNavigation()
    else intent.getBooleanExtra("television",false) && !intent.getBooleanExtra(PAD_NAV,false)

internal fun InputEvent.fromController() = device?.pad()==true ||
    isFromSource(InputDevice.SOURCE_GAMEPAD) || isFromSource(InputDevice.SOURCE_JOYSTICK) ||
    (this is KeyEvent && KeyEvent.isGamepadButton(keyCode))

// Only call after the game has had first refusal. Never forward unused pad keys to Compose.
internal fun Activity.blockPadUi(event:InputEvent) = padUiBlocked() && event.fromController()

@Composable internal fun GuardTvDialog() {
    val activity=LocalActivity.current ?: return
    if (!activity.padUiBlocked()) return
    val window=(LocalView.current.parent as? DialogWindowProvider)?.window ?: return
    DisposableEffect(window) {
        val old=window.callback
        val guard=object:Window.Callback by old {
            override fun dispatchKeyEvent(event:KeyEvent) =
                event.fromController() || old.dispatchKeyEvent(event)
            override fun dispatchGenericMotionEvent(event:MotionEvent) =
                event.fromController() || old.dispatchGenericMotionEvent(event)
        }
        window.callback=guard
        onDispose { if(window.callback===guard) window.callback=old }
    }
}
