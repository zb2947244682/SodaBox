package com.jdjy.rapidgba

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.dp
import kotlin.math.abs
import kotlin.math.roundToInt

@Composable
internal fun gridStep(enabled: Boolean): Float =
    if (enabled) with(LocalDensity.current) { 16.dp.roundToPx().toFloat() } else 0f

// Snap centres, with the two travel limits as additional stops so edges remain reachable.
internal fun gridAxis(value: Float, origin: Float, step: Float, low: Float, high: Float): Float {
    if (high <= low) return low
    val raw = value.coerceIn(low, high)
    if (step <= 0f) return raw
    val line = origin + ((raw - origin) / step).roundToInt() * step
    val edge = if (raw - low < high - raw) low else high
    return if (abs(edge - raw) < abs(line - raw)) edge else line.coerceIn(low, high)
}

@Composable
internal fun LayoutGrid(step: Float) {
    if (step <= 0f) return
    Canvas(Modifier.fillMaxSize()) {
        fun lines(extent: Float, point: (Float) -> Offset, end: (Float) -> Offset) {
            val count = (extent / 2 / step).toInt()
            for (i in -count..count) {
                val at = extent / 2 + i * step
                val alpha = when { i == 0 -> .55f; i % 4 == 0 -> .32f; else -> .17f }
                drawLine(Color.Black.copy(alpha), point(at), end(at), 2.dp.toPx())
                drawLine(Color.White.copy(alpha), point(at), end(at), 1.dp.toPx())
            }
        }
        lines(size.width, { Offset(it, 0f) }, { Offset(it, size.height) })
        lines(size.height, { Offset(0f, it) }, { Offset(size.width, it) })
    }
}

@Composable
internal fun GridToggle(placement: ScreenPlacement) {
    ConsoleAction(if (placement.snap) "吸附到网格 · 开" else "吸附到网格 · 关", placement.snap) {
        placement.toggleSnap()
    }
}
