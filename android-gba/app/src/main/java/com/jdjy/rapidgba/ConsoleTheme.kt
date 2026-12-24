package com.jdjy.rapidgba

import androidx.activity.compose.LocalActivity
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.runtime.*
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.core.view.WindowCompat
import com.jdjy.feedback.GameColors
import com.jdjy.feedback.LocalGameColors
import com.zui.compose.ZuiMetrics
import com.zui.compose.ZuiTheme

internal enum class Appearance(val title: String) {
    SYSTEM("跟随系统"), LIGHT("浅色"), DARK("深色")
}

internal val LocalAppearance = compositionLocalOf { Appearance.SYSTEM }
internal val LocalSetAppearance = staticCompositionLocalOf<(Appearance) -> Unit> { {} }
internal val palette: GameColors @Composable get() = requireNotNull(LocalGameColors.current)
internal val ink @Composable get() = palette.text
internal val sub @Composable get() = palette.muted
internal val panel @Composable get() = palette.surface
internal val accent @Composable get() = palette.accent

@Composable
fun ConsoleTheme(content: @Composable () -> Unit) {
    val context = LocalContext.current
    val prefs = remember(context) { context.getSharedPreferences("library", 0) }
    var mode by remember(prefs) { mutableStateOf(
        Appearance.entries.firstOrNull { it.name == prefs.getString("appearance", null) } ?: Appearance.SYSTEM
    ) }
    val system = isSystemInDarkTheme()
    val dark = if (mode == Appearance.SYSTEM) system else mode == Appearance.DARK
    val colors = remember(dark) { GameColors(dark) }
    val change = remember(prefs) { { value: Appearance ->
        prefs.edit().putString("appearance", value.name).apply()
        mode = value
    } }
    val window = LocalActivity.current?.window
    SideEffect {
        if (window != null) WindowCompat.getInsetsController(window, window.decorView).apply {
            isAppearanceLightStatusBars = !dark
            isAppearanceLightNavigationBars = !dark
        }
    }
    CompositionLocalProvider(LocalAppearance provides mode, LocalSetAppearance provides change,
        LocalGameColors provides colors) {
        ZuiTheme(
            dark = dark,
            colors = ZuiTheme.defaults(dark).copy(
                background = colors.canvas, card = colors.surface, popover = colors.surface,
                muted = colors.raised, mutedForeground = colors.muted, secondary = colors.raised,
                accent = colors.selected, border = colors.edge, input = colors.edge,
            ),
            primary = colors.primary,
            metrics = ZuiMetrics(radius = 12.dp, cardRadius = 16.dp),
            content = content,
        )
    }
}
