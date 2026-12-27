package com.jdjy.rapidgba

import com.jdjy.theme.*

import android.graphics.Paint
import android.graphics.Typeface
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.drawscope.*
import androidx.compose.ui.unit.*
import kotlin.math.roundToInt

// Wider portrait windows have room for a taller LCD above the controls.
internal fun hingeY(width: Int, height: Int): Float {
    val extra = ((width - height * .60f) * .60f).coerceIn(0f, height * .10f)
    return minOf(height * .46f + extra, width * 1.04f)
}

internal fun portraitScreen(width: Int, height: Int): IntRect {
    val hinge = hingeY(width, height)
    // Use the extra width of 4:3 and 16:10 portrait windows above the controls.
    val wide = width >= height * .60f
    val unit = if (wide) minOf(width * .96f / 3, hinge * .88f / 2).toInt()
        else minOf(width * .90f / 3, hinge * .72f / 2).toInt()
    val x = (width - unit * 3) / 2
    val y = (hinge * .48f - unit).roundToInt()
    return IntRect(x, y, x + unit * 3, y + unit * 2)
}

// Distances from the LCD bottom and hinge center, in shell units.
internal const val bezelBelowLcd = 7.6f
internal const val hingeRadius = 3f

@Composable
internal fun FlatControl(text: String, mask: Int, held: Int, down: Boolean) {
    if(com.jdjy.theme.ArtControl(text,mask,down,held)) return
    val style=palette
    if(mask==240 && !style.pixel) return com.jdjy.theme.MetalRocker(style,held,true)
    val night = style.dark
    val button = when(mask) {
        1,2 -> palette.face
        1024,2048 -> palette.turbo
        else -> null
    }
    val paint = remember {
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            typeface = Typeface.DEFAULT_BOLD
            textAlign = Paint.Align.CENTER
        }
    }
    Canvas(Modifier.fillMaxSize()) {
        val w = size.width
        val h = size.height
        val edge = minOf(w,h) * .035f
        val light = if (night) Color(0xff9aabce) else Color.White
        val dark = Color(0xff151515)
        if (mask == 240) {
            val u = w / 10
            val cross = Path().apply {
                moveTo(3.3f*u,0f); lineTo(6.7f*u,0f); lineTo(6.7f*u,3.3f*u)
                lineTo(w,3.3f*u); lineTo(w,6.7f*u); lineTo(6.7f*u,6.7f*u)
                lineTo(6.7f*u,h); lineTo(3.3f*u,h); lineTo(3.3f*u,6.7f*u)
                lineTo(0f,6.7f*u); lineTo(0f,3.3f*u); lineTo(3.3f*u,3.3f*u); close()
            }
            drawPath(cross, dark.copy(.72f))
            drawPath(cross, light, style = Stroke(edge*.5f, join = StrokeJoin.Round))
            repeat(4) { index ->
                val bit = when (index) { 0 -> 64; 1 -> 16; 2 -> 128; else -> 32 }
                val active = held and bit != 0
                rotate(90f * index) {
                    if (active) drawRoundRect(light, Offset(3.5f*u,.2f*u), Size(3*u,3*u), CornerRadius(.4f*u))
                    val color = if (active) dark else light
                    drawLine(color, Offset(4.25f*u,2*u), Offset(5*u,1.25f*u), .28f*u, StrokeCap.Round)
                    drawLine(color, Offset(5*u,1.25f*u), Offset(5.75f*u,2*u), .28f*u, StrokeCap.Round)
                }
            }
            return@Canvas
        }
        val ink = if (down || button!=null) dark else light
        val inset = Offset(edge,edge)
        val bounds = Size(w-2*edge,h-2*edge)
        drawRoundRect(if (down) light else button ?: dark.copy(.72f), inset, bounds, CornerRadius(h/2))
        drawRoundRect(if(button==null) light else deep, inset, bounds, CornerRadius(h/2), style = Stroke(edge))
        if(button!=null) keyDetail(style,down)
        when (text) {
            "录制" -> drawCircle(ink, h*.23f)
            "停止录制" -> drawRect(ink, Offset(w*.31f,h*.31f), Size(w*.38f,h*.38f))
            "菜单" -> for (i in -1..1) {
                val y = h*(.5f+i*.15f)
                drawLine(ink, Offset(w*.29f,y), Offset(w*.71f,y), edge*1.5f, StrokeCap.Round)
            }
            "横竖屏" -> rotationIcon(ink)
            "滤镜" -> for (i in 0..2) rotate(i*120f) {
                drawCircle(ink, h*.16f, Offset(w/2,h*.36f), style = Stroke(edge))
            }
            else -> {
                val label = if (mask >= 1024) text.take(1) else com.jdjy.feedback.uiText(text)
                paint.color = ink.toArgb()
                paint.textSize = h * .51f
                paint.textSize *= minOf(1f, w*.78f / paint.measureText(label))
                drawContext.canvas.nativeCanvas.drawText(label, w/2, (h-paint.ascent()-paint.descent())/2, paint)
            }
        }
    }
}


internal fun DrawScope.rotationIcon(color: Color) {
    val u = size.minDimension / 100f
    val line = Stroke(4f * u, cap = StrokeCap.Round)
    rotate(-35f) {
        drawRoundRect(color, center - Offset(13f, 21f) * u, Size(26f * u, 42f * u),
            CornerRadius(4f * u), style = line)
    }
    repeat(2) { side ->
        rotate(side * 180f) {
            drawArc(color, -105f, 85f, false, center - Offset(32f, 32f) * u,
                Size(64f * u, 64f * u), style = line)
            val tip = center + Offset(30f, -11f) * u
            drawLine(color, tip, tip + Offset(-10f, -4f) * u, line.width, StrokeCap.Round)
            drawLine(color, tip, tip + Offset(4f, -10f) * u, line.width, StrokeCap.Round)
        }
    }
}
