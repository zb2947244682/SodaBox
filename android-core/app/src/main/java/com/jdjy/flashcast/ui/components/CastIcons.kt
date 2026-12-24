package com.jdjy.flashcast.ui.components

import androidx.compose.foundation.layout.size
import androidx.compose.foundation.Image
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.runtime.Composable
import com.zui.compose.ButtonVariant
import com.zui.compose.ZuiButton
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.PathParser
import androidx.compose.ui.unit.dp

// 原创 24 × 24 线稿。每个图标只在首次显示时构造路径。
enum class CastIcon(private val path: String, private val solid: Boolean = false) {
    Cast("M3 10 V6 Q3 4 5 4 H19 Q21 4 21 6 V16 Q21 18 19 18 H14 M3 13 Q9 13 10 20 M3 16.5 Q6 16.5 6.5 20 M3 20 H3.15 M12 8 L16 10.5 L12 13 Z"),
    Receive("M8 5 H5 Q3 5 3 7 V15 Q3 17 5 17 H19 Q21 17 21 15 V7 Q21 5 19 5 H16 M12 3 V13 M8.5 9.5 L12 13 L15.5 9.5 M12 17 V21 M8 21 H16"),
    Monitor("M5 4 H19 Q21 4 21 6 V15 Q21 17 19 17 H5 Q3 17 3 15 V6 Q3 4 5 4 Z M12 17 V21 M8 21 H16"),
    Phone("M8 2 H16 Q18 2 18 4 V20 Q18 22 16 22 H8 Q6 22 6 20 V4 Q6 2 8 2 Z M10 5 H14 M11 19 H13"),
    Scan("M3 8 V5 Q3 3 5 3 H8 M16 3 H19 Q21 3 21 5 V8 M21 16 V19 Q21 21 19 21 H16 M8 21 H5 Q3 21 3 19 V16 M7 7 H10 V10 H7 Z M14 7 H17 V10 H14 Z M7 14 H10 V17 H7 Z M14 14 V17 H17 M17 14 H17.1"),
    Refresh("M20 10 C19 5 13 2 8 5 C6 6 5 7 4 9 M20 5 V10 H15 M4 14 C5 19 11 22 16 19 C18 18 19 17 20 15 M4 19 V14 H9"),
    Tune("M3 7 H7 M12 7 H21 M3 17 H12 M17 17 H21 M7 7 C7 3.5 12 3.5 12 7 C12 10.5 7 10.5 7 7 Z M12 17 C12 13.5 17 13.5 17 17 C17 20.5 12 20.5 12 17 Z"),
    Star("M12 3 L14.9 8.6 L21.2 9.6 L16.6 14.1 L17.7 20.5 L12 17.6 L6.3 20.5 L7.4 14.1 L2.8 9.6 L9.1 8.6 Z"),
    Edit("M4 16 L16 4 Q17.5 2.5 19 4 L20 5 Q21.5 6.5 20 8 L8 20 L3 21 Z M14 6 L18 10 M13 20 H21"),
    Copy("M8 11 Q8 9 10 9 H18 Q20 9 20 11 V19 Q20 21 18 21 H10 Q8 21 8 19 Z M4 15 V5 Q4 3 6 3 H15"),
    Check("M4 12 L9.5 17.5 L20 6.5"),
    Close("M6 6 L18 18 M18 6 L6 18"),
    Pause("M6 5 Q6 4 7 4 H9 Q10 4 10 5 V19 Q10 20 9 20 H7 Q6 20 6 19 Z M14 5 Q14 4 15 4 H17 Q18 4 18 5 V19 Q18 20 17 20 H15 Q14 20 14 19 Z", true),
    Play("M6 5 Q6 3 8 4 L20 11 Q21.5 12 20 13 L8 20 Q6 21 6 19 Z", true),
    Stop("M7 5 H17 Q19 5 19 7 V17 Q19 19 17 19 H7 Q5 19 5 17 V7 Q5 5 7 5 Z", true),
    Disconnect("M4 9 V6 Q4 4 6 4 H18 Q20 4 20 6 V14 Q20 16 18 16 H14 M4 14 L10 20 M4 20 L10 14 M14 20 H18"),
    Auto("M7 4 H5 Q3 4 3 6 V9 M17 4 H19 Q21 4 21 6 V9 M3 15 V18 Q3 20 5 20 H7 M17 20 H19 Q21 20 21 18 V15 M8 12 L11 15 L16.5 9"),
    Expand("M4 10 V4 H10 M14 4 H20 V10 M20 14 V20 H14 M10 20 H4 V14"),
    Sound("M3 9 H7 L12 5 V19 L7 15 H3 Z M15.5 9 Q18 12 15.5 15 M18.5 5.5 Q24 12 18.5 18.5"),
    Muted("M3 9 H7 L12 5 V19 L7 15 H3 Z M16 9.5 L21 14.5 M21 9.5 L16 14.5"),
    Mic("M9 6 C9 2 15 2 15 6 V12 C15 16 9 16 9 12 Z M5 11 C5 21 19 21 19 11 M12 18.5 V22"),
    Fast("M14 2 L4 14 H11 L10 22 L20 10 H13 Z"),
    Adaptive("M3 12 H7 L10 5 L14 19 L17 12 H21");

    val vector by lazy { buildVector(solid) }
    val filledStar by lazy { buildVector(true) }

    private fun buildVector(filled: Boolean): ImageVector {
        val ink = SolidColor(Color.Black)
        return ImageVector.Builder(name, 24.dp, 24.dp, 24f, 24f).apply {
            addPath(
                pathData = PathParser().parsePathString(path).toNodes(),
                fill = if (filled) ink else null,
                stroke = if (filled) null else ink,
                strokeLineWidth = 1.85f,
                strokeLineCap = StrokeCap.Round,
                strokeLineJoin = StrokeJoin.Round,
            )
        }.build()
    }
}

@Composable
fun CastGlyph(icon: CastIcon, tint: Color, modifier: Modifier = Modifier) {
    Image(icon.vector, contentDescription = null, modifier = modifier.size(21.dp), colorFilter = ColorFilter.tint(tint))
}

@Composable
fun IconAction(
    icon: CastIcon,
    label: String,
    onClick: () -> Unit,
    tint: Color = Color(0xFF97BFFF),
    enabled: Boolean = true,
    selected: Boolean = false,
) {
    ZuiButton(onClick, Modifier.size(48.dp), variant = ButtonVariant.Ghost, enabled = enabled, iconOnly = true) {
        val image = if (icon == CastIcon.Star && selected) icon.filledStar else icon.vector
        Image(image, label, Modifier.size(23.dp), colorFilter = ColorFilter.tint(tint))
    }
}
