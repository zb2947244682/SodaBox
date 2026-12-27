package com.jdjy.feedback

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.platform.LocalDensity

internal const val SLOT_COUNT = 5
internal fun nextSlot(slot: Int) = slot % SLOT_COUNT + 1

// The parent owns hit testing, layout editing and opacity in both emulators.
@Composable
internal fun SlotButton(slot: Int, down: Boolean, flat: Boolean) {
    if(com.jdjy.theme.ArtControl("槽位 $slot",0,down)) return
    val style=com.jdjy.rapidgba.palette
    BoxWithConstraints(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
        val diameter = minOf(maxWidth, maxHeight)
        Canvas(Modifier.size(diameter)) {
            val u = size.minDimension / 100f
            val ink = Color(0xffeef5ff)
            drawCircle(if (down) style.accent else if (flat) style.frame.copy(.83f) else style.frame)
            drawCircle(style.trim, 47*u, style = Stroke(3*u))
            drawArc(ink, -60f, 280f, false, Offset(18*u,18*u), Size(64*u,64*u),
                style = Stroke(5*u, cap = StrokeCap.Round))
            val tip = Offset(26*u,29*u)
            drawLine(ink, tip, Offset(24*u,43*u), 5*u, StrokeCap.Round)
            drawLine(ink, tip, Offset(12*u,30*u), 5*u, StrokeCap.Round)
        }
        BasicText(slot.toString(), style = TextStyle(color = Color.White, fontWeight = FontWeight.Bold,
            fontSize = with(LocalDensity.current) { (diameter * .40f).toSp() }))
    }
}
