package com.jdjy.litebox

import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp
import com.zui.compose.ZuiText

internal var translateLabel: (String) -> String = { it }

val ink = Color(0xfff1f5ff)
val sub = Color(0xffaab9d3)
val panel = Color(0xff162237)
val accent = Color(0xff9cb8ff)
@Composable
fun Label(
    t: String,
    size: Int = 15,
    c: Color = ink,
    bold: Boolean = false,
    m: Modifier = Modifier,
    literal: Boolean = false,
) {
    ZuiText(
        if (literal) t else translateLabel(t),
        modifier = m,
        color = c,
        style =
            TextStyle(
                fontSize = size.sp,
                lineHeight = (size + 7).sp,
                fontWeight = if (bold) FontWeight.Bold else FontWeight.Normal,
            ),
    )
}
