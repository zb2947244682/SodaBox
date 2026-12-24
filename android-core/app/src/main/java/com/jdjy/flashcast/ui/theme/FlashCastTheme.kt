package com.jdjy.flashcast.ui.theme

import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import com.jdjy.flashcast.ui.components.BrandBlue
import com.zui.compose.ZuiMetrics
import com.zui.compose.ZuiTheme

private val castColors = ZuiTheme.defaults(true).copy(
    background = Color(0xFF0B1220),
    card = Color(0xFF151F31),
    popover = Color(0xFF151F31),
    muted = Color(0xFF101B2F),
    mutedForeground = Color(0xFFAFBFD7),
    secondary = Color(0xFF21314C),
    accent = Color(0xFF273956),
    border = Color(0xFF344662),
    input = Color(0xFF526787),
    destructive = Color(0xFFBE343E),
    destructiveForeground = Color.White,
)

@Composable
fun FlashCastTheme(content: @Composable () -> Unit) {
    ZuiTheme(
        dark = true,
        colors = castColors,
        primary = BrandBlue,
        metrics = ZuiMetrics(radius = 12.dp, cardRadius = 16.dp),
        content = content,
    )
}
