package com.jdjy.rapidgba

import androidx.compose.ui.res.imageResource

import com.jdjy.theme.*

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
internal val palette: ResolvedTheme @Composable get() = LocalMint.current
internal val ink @Composable get() = palette.text
internal val sub @Composable get() = palette.muted
internal val panel @Composable get() = palette.surface
internal val accent @Composable get() = palette.accent

@Composable
fun ConsoleTheme(
    skinName: String? = null,
    appearanceName: String? = null,
    language: String? = null,
    platform: String = "gba",
    content: @Composable () -> Unit,
) {
    val context = LocalContext.current
    val prefs = remember(context) { context.getSharedPreferences("library", 0) }
    var mode by remember(prefs) { mutableStateOf(
        Appearance.entries.firstOrNull { it.name == (appearanceName ?: prefs.getString("appearance", null)) } ?: Appearance.SYSTEM
    ) }
    val system = isSystemInDarkTheme()
    val dark = if (mode == Appearance.SYSTEM) system else mode == Appearance.DARK
    val identity=remember(context,skinName,language) { ArcadeIdentity(context.applicationContext as com.jdjy.feedback.EmulatorApp,skinName,language) }
    val systemConfig=androidx.compose.ui.platform.LocalConfiguration.current
    val activity=LocalActivity.current
    val tv=(activity as? HomeActivity)?.television ?: (activity?.intent?.getBooleanExtra("television",false)==true)
    val size=ThemeWindow(systemConfig.screenWidthDp,systemConfig.screenHeightDp,tv,platform)
    val colors=remember(dark,identity.skin,size) { ResolvedTheme(identity.skin,dark,size) }
    val config=remember(systemConfig,identity.tag) {
        android.content.res.Configuration(systemConfig).apply {
            if(identity.tag.isNotEmpty()) setLocales(android.os.LocaleList.forLanguageTags(identity.tag))
        }
    }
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
    val overlay = com.jdjy.overlay.rememberOverlay()
    val options = remember(overlay) { DeckOptions(context.applicationContext,overlay) }
    CompositionLocalProvider(LocalIdentity provides identity, LocalArtwork provides artwork(colors), LocalArt provides androidx.compose.ui.graphics.ImageBitmap.imageResource(R.drawable.orbit),
        com.jdjy.controller.ControllerFont provides androidx.compose.ui.text.font.FontFamily.SansSerif,
        androidx.compose.ui.platform.LocalConfiguration provides config, LocalDeckOptions provides options, LocalAppearance provides mode, LocalSetAppearance provides change,
        LocalMint provides colors, LocalGameColors provides remember(colors) {
            with(colors) {
                GameColors(dark,canvas=canvas,surface=surface,raised=raised,selected=selected,
                    edge=edge,text=text,muted=muted,accent=accent,highlight=highlight,
                    danger=danger,positive=positive,primary=primary,onPrimary=onPrimary)
            }
        }) {
        ZuiTheme(
            dark = dark,
            colors = ZuiTheme.defaults(dark).copy(
                background = colors.canvas, card = colors.surface, popover = colors.surface,
                muted = colors.raised, mutedForeground = colors.muted, secondary = colors.raised,
                accent = colors.selected, border = colors.edge, input = colors.edge,
            ),
            primary = colors.primary,
            metrics = ZuiMetrics(radius = colors.radius.dp, cardRadius = colors.radius.dp),
            content = {
                content()
                DeckOptionsDialog(options)
            },
        )
    }
}
