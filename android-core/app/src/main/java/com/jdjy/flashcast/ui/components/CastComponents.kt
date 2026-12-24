package com.jdjy.flashcast.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.zui.compose.ButtonVariant
import com.zui.compose.ZuiButton
import com.zui.compose.ZuiCard
import com.zui.compose.ZuiHeading
import com.zui.compose.ZuiRow
import com.zui.compose.ZuiSize
import com.zui.compose.ZuiStack
import com.zui.compose.ZuiSwitchRow
import com.zui.compose.ZuiText
import com.zui.compose.ZuiTheme

val BrandBlue = Color(0xFF2563EB)
val AccentCyan = Color(0xFF22D3EE)

@Composable
fun SectionCard(
    title: String,
    modifier: Modifier = Modifier,
    subtitle: String? = null,
    content: @Composable ColumnScope.() -> Unit,
) {
    ZuiCard(modifier.fillMaxWidth(), padding = 16.dp, gap = 12.dp) {
        ZuiStack(gap = 4.dp) {
            ZuiHeading(title, style = ZuiTheme.typography.body.copy(fontWeight = FontWeight.SemiBold))
            if (!subtitle.isNullOrBlank()) {
                ZuiText(subtitle, style = ZuiTheme.typography.caption, color = ZuiTheme.colors.mutedForeground)
            }
        }
        Column(content = content)
    }
}

@Composable
fun SwitchRow(
    icon: CastIcon,
    text: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
    enabled: Boolean = true,
    subtitle: String? = null,
) {
    ZuiSwitchRow(text, checked, onCheckedChange, description = subtitle, enabled = enabled) {
        CastGlyph(icon, Color(0xFF97BFFF))
    }
}

@Composable
fun StatRow(label: String, value: String) {
    ZuiRow(Modifier.fillMaxWidth()) {
        ZuiText(label, Modifier.weight(1f), ZuiTheme.typography.label, ZuiTheme.colors.mutedForeground)
        ZuiText(value, style = ZuiTheme.typography.label)
    }
}

enum class ActionStyle { Primary, Outline, Danger }

@Composable
fun CastAction(
    icon: CastIcon,
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    style: ActionStyle = ActionStyle.Outline,
) {
    val variant = when (style) {
        ActionStyle.Primary -> ButtonVariant.Default
        ActionStyle.Outline -> ButtonVariant.Outline
        ActionStyle.Danger -> ButtonVariant.Destructive
    }
    ZuiButton(onClick, modifier, variant = variant, size = ZuiSize.Large, enabled = enabled) {
        CastGlyph(icon, if (style == ActionStyle.Outline) Color(0xFF97BFFF) else Color.White)
        ZuiText(text)
    }
}

@Composable
fun StatusDot(color: Color, modifier: Modifier = Modifier) {
    Box(modifier.size(8.dp).background(color, CircleShape))
}

fun formatBitrate(bps: Long): String = when {
    bps <= 0 -> "—"
    bps >= 1_000_000 -> "%.1f Mbps".format(bps / 1_000_000.0)
    bps >= 1_000 -> "%.0f Kbps".format(bps / 1_000.0)
    else -> "$bps bps"
}
