package com.jdjy.litebox

import android.content.Intent
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.*
import androidx.compose.ui.geometry.*
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.drawscope.*
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.*
import com.jdjy.flashcast.MainActivity
import com.jdjy.flashcast.ui.theme.FlashCastTheme
import com.zui.compose.*

internal val tools = listOf("哔哩哔哩下载", "远程协助", "投屏器", "令盾验证码", "打赏", "关于", "文件管理")
internal val desc = listOf("解析链接，保存视频", "连接电脑，收发文件", "共享屏幕，接收投屏", "动态口令与备份", "请作者喝杯咖啡", "版本与使用说明", "双栏浏览，批量整理")
internal val hues =
    listOf(Color(0xffff91b4), Color(0xffb09aff), Color(0xff78c6ff), Color(0xff55dbc3), Color(0xffff8296), Color(0xff9cb8ff), Color(0xff49e5ce))

@Composable
fun Action(t: String, primary: Boolean = false, click: () -> Unit) {
    ZuiButton(click, variant = if (primary) ButtonVariant.Default else ButtonVariant.Outline) {
        ZuiText(t)
    }
}

@Composable
fun CardBox(content: @Composable ColumnScope.() -> Unit) {
    Column(
        Modifier.fillMaxWidth().background(panel, RoundedCornerShape(20.dp)).padding(17.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
        content = content,
    )
}

@Composable
fun Stack(content: @Composable ColumnScope.() -> Unit) {
    Column(
        Modifier.fillMaxWidth().verticalScroll(rememberScrollState()).padding(18.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
        content = content,
    )
}

@Composable
fun Glyph(i: Int) {
    val tint = hues[i]
    Canvas(
        Modifier.size(52.dp).background(tint.copy(.13f), RoundedCornerShape(16.dp)).padding(10.dp)
    ) {
        scale(size.width / 32, pivot = Offset.Zero) {
            fun line(x: Float, y: Float, u: Float, v: Float) =
                drawLine(tint, Offset(x, y), Offset(u, v), 2.4f, StrokeCap.Round)
            fun frame(x: Float, y: Float, w: Float, h: Float, r: Float) =
                drawRoundRect(tint, Offset(x, y), Size(w, h), CornerRadius(r), Stroke(2.3f))
            when (i) {
                6 -> {
                    frame(2f, 8f, 28f, 20f, 4f)
                    line(4f, 8f, 4f, 4f)
                    line(4f, 4f, 12f, 4f)
                    line(12f, 4f, 16f, 8f)
                    line(16f, 12f, 16f, 24f)
                }
                0 -> {
                    frame(3f, 8f, 26f, 20f, 5f)
                    line(10f, 3f, 15f, 8f)
                    line(22f, 3f, 17f, 8f)
                    line(11f, 15f, 11f, 20f)
                    line(21f, 15f, 21f, 20f)
                }
                1 -> {
                    frame(2f, 4f, 28f, 19f, 3f)
                    line(16f, 25f, 16f, 29f)
                    line(10f, 29f, 22f, 29f)
                    line(10f, 14f, 21f, 14f)
                    line(17f, 10f, 21f, 14f)
                    line(17f, 18f, 21f, 14f)
                }
                2 -> {
                    frame(2f, 4f, 28f, 19f, 3f)
                    line(16f, 25f, 16f, 29f)
                    line(10f, 29f, 22f, 29f)
                    line(12f, 15f, 16f, 11f)
                    line(16f, 11f, 20f, 15f)
                    line(16f, 11f, 16f, 19f)
                }
                3 -> {
                    drawPath(
                        Path().apply {
                            moveTo(16f, 2f)
                            lineTo(28f, 7f)
                            quadraticTo(28f, 24f, 16f, 30f)
                            quadraticTo(4f, 24f, 4f, 7f)
                            close()
                        },
                        tint,
                        style = Stroke(2.3f),
                    )
                    line(11f, 16f, 15f, 20f)
                    line(15f, 20f, 22f, 12f)
                }
                4 -> drawPath(
                    Path().apply {
                        moveTo(16f, 28f)
                        cubicTo(13f, 25f, 3f, 18f, 3f, 11f)
                        cubicTo(3f, 4f, 11f, 1f, 16f, 8f)
                        cubicTo(21f, 1f, 29f, 4f, 29f, 11f)
                        cubicTo(29f, 18f, 19f, 25f, 16f, 28f)
                        close()
                    },
                    tint,
                )
                5 -> {
                    drawCircle(tint, 13f, Offset(16f, 16f), style = Stroke(2.3f))
                    drawCircle(tint, 1.6f, Offset(16f, 10f))
                    line(16f, 15f, 16f, 23f)
                }
            }
        }
    }
}

@Composable
internal fun ToolHeader(title: String, back: () -> Unit, actions: @Composable RowScope.() -> Unit) {
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 10.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        ZuiButton(back, variant = ButtonVariant.Ghost, iconOnly = true) {
            ZuiIcon(Lucide.ArrowLeft, "返回")
        }
        Label(title, 19, ink, true, Modifier.weight(1f))
        actions()
    }
}

@Composable
internal fun SheetAction(icon: Lucide, title: String, danger: Boolean = false, click: () -> Unit) {
    Row(
        Modifier.fillMaxWidth().clickable(onClick = click).padding(vertical = 10.dp),
        horizontalArrangement = Arrangement.spacedBy(14.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        val color = if (danger) Color(0xffff98a3) else ink
        ZuiIcon(icon, null, tint = color)
        Label(title, 16, color)
    }
}

