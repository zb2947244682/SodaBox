package com.jdjy.rapidgba

import com.jdjy.controller.blockPadUi

import com.jdjy.transfer.takeScan
import android.os.Bundle
import android.content.Intent
import android.net.Uri
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.*
import com.zui.compose.*

@Composable
fun Label(
    t: String,
    size: Int = 15,
    c: Color = ink,
    bold: Boolean = false,
    m: Modifier = Modifier,
    literal: Boolean = false,
) {
    ZuiText(
        if (literal) t else mintText(t),
        modifier = m,
        color = c,
        style =
            TextStyle(
                fontFamily = if(bold) headingFont else mintFont,
                fontSize = size.sp,
                lineHeight = (size + 7).sp,
                fontWeight = if (bold && !displayFace) FontWeight.Bold else FontWeight.Normal,
            ),
    )
}
class HomeActivity : ComponentActivity() {
    internal val nativeTv by lazy {
        intent.component?.className?.endsWith(".Television") == true ||
            resources.configuration.uiMode and android.content.res.Configuration.UI_MODE_TYPE_MASK ==
                android.content.res.Configuration.UI_MODE_TYPE_TELEVISION ||
            packageManager.hasSystemFeature(android.content.pm.PackageManager.FEATURE_LEANBACK)
    }
    internal var television by mutableStateOf(false)
    internal fun useTv(value: Boolean) {
        getSharedPreferences("library", 0).edit().putBoolean("tvLayout", value).apply()
        television = value
        requestedOrientation = if (value) android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
            else android.content.pm.ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
    }
    internal val updates by lazy { com.jdjy.updates.LatestApk(this) }

    override fun onResume() {
        super.onResume()
        updates.resume()
    }

    override fun onPause() {
        updates.pause()
        super.onPause()
    }

    internal var receiveShortcut by mutableStateOf<String?>(null)
    internal var joystick: ((android.view.MotionEvent) -> Unit)? = null
    internal var clearPad: (() -> Unit)? = null

    override fun dispatchGenericMotionEvent(event: android.view.MotionEvent): Boolean {
        val handler = joystick
        if (handler != null && event.isFromSource(android.view.InputDevice.SOURCE_JOYSTICK) &&
            event.action == android.view.MotionEvent.ACTION_MOVE) {
            handler(event)
            return true
        }
        return blockPadUi(event) || super.dispatchGenericMotionEvent(event)
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (!hasFocus) clearPad?.invoke()
        if (hasFocus) enterFullscreen()
    }

    private fun enterFullscreen() {
        androidx.core.view.WindowCompat.getInsetsController(window, window.decorView).apply {
            systemBarsBehavior = androidx.core.view.WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            hide(androidx.core.view.WindowInsetsCompat.Type.systemBars())
        }
    }

    internal var gameInput: ((android.view.KeyEvent) -> Boolean)? = null

    // Deliver mapped D-pad keys before Compose consumes them for focus navigation.
    // Public Activity override. AndroidX also declares the inherited method on its restricted base.
    @android.annotation.SuppressLint("RestrictedApi")
    override fun dispatchKeyEvent(event: android.view.KeyEvent): Boolean {
        if (showBoot && event.keyCode in listOf(android.view.KeyEvent.KEYCODE_DPAD_CENTER,
                android.view.KeyEvent.KEYCODE_ENTER,android.view.KeyEvent.KEYCODE_BUTTON_A)) return true
        if ((event.action == android.view.KeyEvent.ACTION_DOWN ||
                event.action == android.view.KeyEvent.ACTION_UP) && gameInput?.invoke(event) == true)
            return true
        return blockPadUi(event) || super.dispatchKeyEvent(event)
    }

    private var showBoot by mutableStateOf(false)
    private var incoming by mutableStateOf<Uri?>(null)

    private fun receive(intent: Intent) {
        if (intent.action.isReceiveShortcut()) {
            if (!intent.takeScan()) {
                intent.action = Intent.ACTION_MAIN
                return
            }
            if (gameInput == null) {
                incoming = null
                receiveShortcut = intent.action
            } else android.widget.Toast.makeText(this, com.jdjy.feedback.uiText("请先返回游戏库再接收文件"), android.widget.Toast.LENGTH_LONG).show()
            return
        }
        if (intent.action != Intent.ACTION_VIEW) return
        incoming = intent.data?.takeIf { it.scheme == "content" || it.scheme == "file" }
        if (gameInput != null && incoming != null)
            android.widget.Toast.makeText(this, com.jdjy.feedback.uiText("请先返回游戏库，再打开所选游戏"), android.widget.Toast.LENGTH_LONG).show()
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        com.jdjy.stream.GameStreamService.owner.get()?.stop()
        showBoot = false
        setIntent(intent)
        receive(intent)
    }

    override fun onSaveInstanceState(outState: Bundle) {
        outState.putParcelable("incomingRom", incoming)
        super.onSaveInstanceState(outState)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        androidx.core.view.WindowCompat.setDecorFitsSystemWindows(window, false)
        enterFullscreen()
        television = nativeTv || getSharedPreferences("library", 0).getBoolean("tvLayout", false)
        if (television) {
            requestedOrientation = android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
        }
        if (savedInstanceState == null) receive(intent)
        else incoming = savedInstanceState.getParcelable("incomingRom")
        showBoot = savedInstanceState == null && intent.action == Intent.ACTION_MAIN
        setContent {
            ConsoleTheme {
                androidx.compose.foundation.layout.Box {
                    if(!showBoot) com.jdjy.arcade.Arcade(incoming, { incoming = null }) { finish() }
                    if (showBoot) MintBoot { showBoot = false }
                }
            }
        }
    }
}
