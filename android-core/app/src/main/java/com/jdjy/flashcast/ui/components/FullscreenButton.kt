package com.jdjy.flashcast.ui.components

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.runtime.Composable
import com.zui.compose.ButtonVariant
import com.zui.compose.ZuiButton
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp

/** 保留 48dp 触控区，深色圆底使白色图标在亮色视频上也清晰可见。 */
@Composable
internal fun FullscreenButton(
    fullscreen: Boolean,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
) {
    ZuiButton(
        variant = ButtonVariant.Ghost,
        iconOnly = true,
        shape = CircleShape,
        onClick = onClick,
        modifier = modifier.size(48.dp).semantics {
            contentDescription = if (fullscreen) "退出全屏" else "全屏显示"
        },
    ) {
        Canvas(Modifier.size(38.dp).background(Color(0xA6000000), CircleShape)) {
            val near = 4.dp.toPx()
            val far = 10.dp.toPx()
            val corner = if (fullscreen) near else far
            val end = if (fullscreen) far else near
            val stroke = 2.dp.toPx()
            for (x in listOf(-1, 1)) {
                for (y in listOf(-1, 1)) {
                    val origin = center + Offset(x * corner, y * corner)
                    drawLine(Color.White, origin, center + Offset(x * end, y * corner), stroke, StrokeCap.Round)
                    drawLine(Color.White, origin, center + Offset(x * corner, y * end), stroke, StrokeCap.Round)
                }
            }
        }
    }
}
