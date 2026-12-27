package com.jdjy.rapidgba

import android.content.Context
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.*
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.*
import kotlin.math.roundToInt

// Fractions of the available travel, independent of pixel density and zoom.
// A missing axis keeps the platform's own default (e.g. top aligned in portrait).
internal class ScreenPlacement(context: Context, system: String, portrait: Boolean) {
    private val prefs = context.getSharedPreferences("screenPlacement", 0)
    private val key = system + if (portrait) ".portrait" else ".landscape"
    private fun read() = Offset(prefs.getFloat("$key.x", -1f), prefs.getFloat("$key.y", -1f))
    private var position by mutableStateOf(read())

    fun place(rect: IntRect, width: Int, height: Int): IntRect {
        fun axis(value: Float, origin: Int, room: Int) =
            if (value < 0f || room <= 0) origin else (value * room).roundToInt().coerceIn(0, room)
        return IntRect(IntOffset(axis(position.x, rect.left, width - rect.width),
            axis(position.y, rect.top, height - rect.height)), rect.size)
    }

    fun move(rect: IntRect, width: Int, height: Int, delta: Offset) {
        fun axis(old: Float, origin: Int, room: Int, change: Float): Float {
            if (room <= 0 || change == 0f) return old
            val start = if (old < 0f) origin.toFloat() / room else old
            return (start + change / room).coerceIn(0f, 1f)
        }
        position = Offset(axis(position.x, rect.left, width - rect.width, delta.x),
            axis(position.y, rect.top, height - rect.height, delta.y))
    }

    fun reset() { position = Offset(-1f, -1f) }
    fun restore() { position = read() }
    fun save() {
        prefs.edit().putFloat("$key.x", position.x).putFloat("$key.y", position.y).apply()
    }
}

@Composable
internal fun rememberScreenPlacement(system: String, portrait: Boolean): ScreenPlacement {
    val context = LocalContext.current
    return remember(context, system, portrait) { ScreenPlacement(context, system, portrait) }
}

@Composable
internal fun BoxScope.ScreenMover(placement: ScreenPlacement, base: IntRect, width: Int, height: Int, close: () -> Unit) {
    DisposableEffect(placement) { onDispose { placement.restore() } }
    BackHandler { close() }
    val fixed = base.width >= width && base.height >= height
    var bottom by remember { mutableStateOf(true) }
    Box(Modifier.fillMaxSize().pointerInput(placement, base, width, height) {
        detectDragGestures { change, delta ->
            change.consume()
            placement.move(base, width, height, delta)
        }
    })
    Column(Modifier.align(if (bottom) Alignment.BottomCenter else Alignment.TopCenter)
        .safeDrawingPadding().padding(6.dp).plate(panel).padding(6.dp),
        horizontalAlignment = Alignment.CenterHorizontally) {
        Label(if (fixed) "画面已铺满，请先调整缩放" else "拖动调整画面位置", 14, ink, true)
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            ConsoleAction("完成", true) { placement.save(); close() }
            ConsoleAction("重置") { placement.reset() }
            ConsoleAction("取消") { close() }
            ConsoleAction(if (bottom) "上移" else "下移") { bottom = !bottom }
        }
    }
}
