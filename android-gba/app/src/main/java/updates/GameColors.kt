package com.jdjy.feedback

import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color

// Null preserves the host application's own palette for other emulator clients.
internal val LocalGameColors = staticCompositionLocalOf<GameColors?> { null }

internal class GameColors(val dark: Boolean) {
    val canvas = if (dark) Color(0xff0c101c) else Color(0xffe7ebf8)
    val surface = if (dark) Color(0xff171c2c) else Color(0xfffafbff)
    val raised = if (dark) Color(0xff22283e) else Color(0xffeef1fc)
    val selected = if (dark) Color(0xff353c60) else Color(0xffd8e1ff)
    val edge = if (dark) Color(0xff404865) else Color(0xffb9c4df)
    val text = if (dark) Color(0xffd8deef) else Color(0xff1b2342)
    val muted = if (dark) Color(0xffa3aecb) else Color(0xff515e80)
    val accent = if (dark) Color(0xffa9baff) else Color(0xff344aa8)
    val highlight = if (dark) Color(0xffebc58e) else Color(0xff644718)
    val danger = if (dark) Color(0xffffa5ad) else Color(0xff9d2442)
    val positive = if (dark) Color(0xff8cd1bc) else Color(0xff136856)
    val primary = if (dark) Color(0xff384c88) else Color(0xff405bb8)
    val onPrimary = if (dark) Color(0xffe0e7ff) else Color.White
    val card = listOf(raised, surface)
    val button = listOf(selected, raised)
    val action = listOf(primary, primary)
}
