package com.jdjy.rapidgba
import com.jdjy.feedback.GameNavigation
import com.jdjy.feedback.GameGrid
import com.jdjy.feedback.gameAction

import android.graphics.Paint
import android.graphics.Typeface
import androidx.compose.animation.core.*
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.drawscope.*
import androidx.compose.ui.graphics.vector.PathParser
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.window.DialogWindowProvider
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.*
import com.jdjy.rapidgba.R

// Both the LCD and the controller use the complete physical viewport.
internal fun lcdBounds(width: Int, height: Int, fit: Boolean, stretch: Boolean = false, zoom: Int = 0): IntRect {
    if (height > width) {
        val frame = portraitScreen(width, height)
        val max = frame.width / 240
        if (zoom < 0 || max == 0) return frame
        val k = if (zoom == 0) max else minOf(zoom, max)
        val x = frame.left + (frame.width - 240*k)/2
        val y = frame.top + (frame.height - 160*k)/2
        return IntRect(x,y,x+240*k,y+160*k)
    }
    if (stretch) return IntRect(0, 0, width, height)
    val available = minOf(width / 240f, height / 160f)
    val factor = if (fit || available < 1) available else kotlin.math.floor(available).let { if (zoom > 0) minOf(it, zoom.toFloat()) else it }
    val w = (240 * factor).toInt()
    val h = (160 * factor).toInt()
    val x = (width - w) / 2
    val y = (height - h) / 2
    return IntRect(x, y, x + w, y + h)
}

@Composable
internal fun ConsoleShell(stretch: Boolean = false) {
    BoxWithConstraints(Modifier.fillMaxSize()) {
        when {
            maxHeight > maxWidth -> FoldingShell()
            stretch -> Spacer(Modifier.fillMaxSize().background(Color.Black))
            else -> LandscapeShell()
        }
    }
}

@Composable
private fun LandscapeShell() {
    Image(
        painterResource(R.drawable.gba_shell),
        null,
        Modifier.fillMaxSize(),
        contentScale = ContentScale.FillBounds,
        colorFilter = if (palette.dark) ColorFilter.tint(Color(0xff465070), BlendMode.Modulate) else null,
    )
    Spacer(
        Modifier.fillMaxSize()
            .background(Brush.verticalGradient(listOf(Color(0x20100b39), Color(0x38110d32))))
    )
}

@Composable
internal fun ConsolePanel(
    modifier: Modifier = Modifier,
    colors: List<Color> = palette.card,
    content: @Composable ColumnScope.() -> Unit,
) {
    val shape = RoundedCornerShape(21.dp)
    Column(
        modifier.fillMaxWidth()
            .border(1.dp, palette.edge, shape)
            .background(panel, shape)
            .padding(6.dp)
            .background(
                Brush.linearGradient(colors),
                RoundedCornerShape(16.dp),
            )
            .padding(14.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
        content = content,
    )
}

@Composable
internal fun ConsoleAction(label: String, active: Boolean = false, onClick: () -> Unit) {
    ConsoleTile(label, active, Modifier, onClick)
}

@Composable
internal fun RowScope.MenuTile(label: String, active: Boolean = false, onClick: () -> Unit) {
    ConsoleTile(label, active, Modifier.weight(1f).heightIn(min = 46.dp), onClick)
}

@Composable
private fun ConsoleTile(label: String, active: Boolean, modifier: Modifier, onClick: () -> Unit) {
    val shape = RoundedCornerShape(11.dp)
    val fill =
        if (active) palette.action else palette.button
    Box(
        modifier.background(Brush.verticalGradient(fill), shape)
            .border(1.dp, if (active) accent else palette.edge, shape)
            .clickable(onClick = onClick)
            .defaultMinSize(minWidth = 38.dp, minHeight = 37.dp)
            .padding(horizontal = 11.dp, vertical = 6.dp),
        contentAlignment = Alignment.Center,
    ) {
        BasicText(
            com.jdjy.feedback.uiText(label),
            style =
                TextStyle(
                    color = if (active) palette.onPrimary else ink,
                    fontSize = 14.sp,
                    fontWeight = FontWeight.Bold,
                ),
        )
    }
}

// Original 160-unit outlines from the web Dpad.tsx, with a fixed hit area and a tilting cap.
private fun path(data: String) = PathParser().parsePathString(data).toPath()

@Composable
internal fun Rocker(mask: Int) {
    val night = palette.dark
    val dx = (if (mask and 16 != 0) 1f else 0f) - (if (mask and 32 != 0) 1f else 0f)
    val dy = (if (mask and 128 != 0) 1f else 0f) - (if (mask and 64 != 0) 1f else 0f)
    val x by animateFloatAsState(dx, tween(55))
    val y by animateFloatAsState(dy, tween(55))
    val cross = remember {
        path(
            "M61 7Q55 7 55 14V49Q55 55 49 55H14Q7 55 7 62V98Q7 105 14 105H49Q55 105 55 111V146Q55 153 62 153H98Q105 153 105 146V111Q105 105 111 105H146Q153 105 153 98V62Q153 55 146 55H111Q105 55 105 49V14Q105 7 98 7Z"
        )
    }
    val arrow = remember { path("M67 32Q65 32 67 29L78 18Q80 16 82 18L93 29Q95 32 93 32Z") }
    Canvas(Modifier.fillMaxSize()) {
        drawCircle(Color(0x99d4c6ff), center = center + Offset(0f, size.height * .01f))
        drawCircle(
            Brush.radialGradient(
                0f to Color(0xff291d51),
                .82f to Color(0xff413175),
                .94f to Color(0xff584499),
                1f to Color(0xff211645),
                radius = size.width * .5f,
            )
        )
        scale(size.width / 160f, pivot = Offset.Zero) {
            translate(0f, 4f) {
                drawPath(cross, Color(0xff241a45), style = Stroke(10f))
                drawPath(cross, Color(0xff514f66), style = Stroke(4f))
                drawPath(cross, Color(0xff67677a))
            }
        }
    }
    Canvas(
        Modifier.fillMaxSize().graphicsLayer {
            rotationX = -y * 10
            rotationY = x * 10
            translationY = size.height * (-.02f + y * .013f)
            translationX = size.width * x * .013f
            cameraDistance = size.width * 2.1f
        }
    ) {
        scale(size.width / 160f, pivot = Offset.Zero) {
            val edge =
                Brush.linearGradient(
                    if (night) listOf(Color(0xff677694), Color(0xff35425e), Color(0xff182136)) else listOf(Color.White, Color(0xffc9cad7), Color(0xff888a9b), Color(0xff555364)),
                    Offset.Zero,
                    Offset(40f, 160f),
                )
            drawPath(
                cross,
                Brush.verticalGradient(
                    if (night) listOf(Color(0xff485675), Color(0xff303d5a), Color(0xff25304a)) else listOf(Color(0xfff3f3f4), Color(0xffd9dae2), Color(0xffbbbcc9)),
                    endY = 160f,
                ),
            )
            drawPath(cross, edge, style = Stroke(4f))
            listOf(64, 16, 128, 32).forEachIndexed { i, bit ->
                rotate(i * 90f, Offset(80f, 80f)) {
                    translate(0f, 1.7f) { drawPath(arrow, Color.White) }
                    drawPath(arrow, if (night) { if (mask and bit != 0) Color(0xffffcb87) else Color(0xffadbcdb) } else if (mask and bit != 0) Color(0xff5340aa) else Color(0xff9092a3))
                    drawPath(arrow, Color(0xff68697a), style = Stroke(.9f))
                    for (v in listOf(40f, 46f)) {
                        drawLine(
                            if (night) Color(0x448398bb) else Color(0x99ffffff),
                            Offset(68f, v + 1),
                            Offset(92f, v + 1),
                            2f,
                            StrokeCap.Round,
                        )
                        drawLine(
                            Color(0xffa6a7b6),
                            Offset(68f, v),
                            Offset(92f, v),
                            1.4f,
                            StrokeCap.Round,
                        )
                    }
                }
            }
            drawCircle(if (night) Color(0x448398bb) else Color(0x99ffffff), 19f, Offset(80f, 81f))
            drawCircle(
                Brush.radialGradient(
                    if (night) listOf(Color(0xff536482), Color(0xff26334f)) else listOf(Color(0xffefeff6), Color(0xffc2c3d0), Color(0xff8c8b9b)),
                    Offset(85f, 93f),
                    32f,
                ),
                19f,
                Offset(80f, 80f),
            )
            drawCircle(Color(0xffb4b5c2), 19f, Offset(80f, 80f), style = Stroke(1f))
        }
    }
}

@Composable
internal fun KeyCap(text: String, mask: Int, down: Boolean) {
    val travel by animateFloatAsState(if (down) 1f else 0f, tween(50))
    val filming = text == "停止录制"
    val pulse = if (filming) {
        rememberInfiniteTransition(label = "录制提示").animateFloat(
            initialValue = .25f,
            targetValue = 1f,
            animationSpec = infiniteRepeatable(tween(720), RepeatMode.Reverse),
            label = "录制光环",
        )
    } else null
    val night = palette.dark
    val shortcut = mask == 0
    val quick = text.startsWith("快存") || text.startsWith("快读")
    val rapid = mask >= 1024
    val round = mask in 1..2
    val dark = mask in 4..8
    val title = if (rapid) text.take(1) else if (dark) text.uppercase() else com.jdjy.feedback.uiText(text)
    Spacer(
        Modifier.fillMaxSize().drawWithCache {
            val w = size.width
            val h = size.height
            val u =
                h /
                    when {
                        round || rapid -> 13f
                        shortcut -> 7.5f
                        else -> 8f
                    }
            val radius = if (quick) h * .22f else h / 2
            val rise = if (shortcut) u * .4f else u * 1.1f
            val side =
                when {
                    rapid -> Color(0xff851731)
                    shortcut -> Color(0xff151333)
                    dark -> Color(0xff282734)
                    else -> Color(0xff737384)
                }
            val fill =
                when {
                    night && rapid -> Brush.verticalGradient(listOf(Color(0xff99445c), Color(0xff631e3c)))
                    night -> Brush.verticalGradient(listOf(Color(0xff495779), Color(0xff242d47)))
                    rapid -> Brush.verticalGradient(
                        listOf(Color(0xffff787d), Color(0xffd63148), Color(0xffae193a))
                    )
                    round ->
                        Brush.radialGradient(
                            0f to Color(0xfff7f7fe),
                            .57f to Color(0xffcdced9),
                            .63f to Color(0xffb8b8c4),
                            .68f to Color(0xffebedf5),
                            1f to Color(0xffaaaab8),
                            center = Offset(w * .55f, h * .76f),
                            radius = h * .93f,
                        )
                    dark ->
                        Brush.verticalGradient(
                            listOf(Color(0xff838392), Color(0xff4c4b61), Color(0xff3a394a))
                        )
                    shortcut -> Brush.verticalGradient(listOf(Color(0xff494780), Color(0xff24243f)))
                    else ->
                        Brush.linearGradient(
                            listOf(Color(0xfffafafc), Color(0xffd5d5df), Color(0xffaaaaba)),
                            Offset(w * .25f, 0f),
                            Offset(w * .65f, h),
                        )
                }
            val rim =
                Brush.verticalGradient(
                    if (night) listOf(Color(0xff7184aa), Color(0xff182136)) else listOf(Color(0xeaffffff), Color(0x48ffffff), Color(0x96515262))
                )
            val lettering =
                Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    textAlign = Paint.Align.CENTER
                    typeface =
                        Typeface.create(
                            if (round || rapid) "sans-serif-black" else "sans-serif",
                            Typeface.BOLD,
                        )
                    textSize =
                        u *
                            when {
                                round || rapid -> 6.7f
                                dark -> 2.9f
                                shortcut -> 3.3f
                                else -> 4f
                            }
                    if (dark) letterSpacing = .06f
                    if (measureText(title) > w * .86f) textSize *= w * .86f / measureText(title)
                }
            val baseline = h / 2 - (lettering.ascent() + lettering.descent()) / 2
            onDrawBehind {
                fun layer(color: Color, dy: Float, margin: Float) {
                    drawRoundRect(
                        color,
                        Offset(-margin, dy - margin),
                        Size(w + margin * 2, h + margin * 2),
                        CornerRadius(radius + margin),
                    )
                }
                if (!shortcut) {
                    layer(Color(0x56160f39), rise + u * .65f, u * 1.37f)
                    layer(Color(0xffae99f9), rise + u * .28f, u)
                    layer(Color(0xff251e48), rise, u * .85f)
                }
                layer(side, rise, 0f)
                translate(0f, rise * .87f * travel) {
                    drawRoundRect(fill, cornerRadius = CornerRadius(radius))
                    drawRoundRect(rim, cornerRadius = CornerRadius(radius), style = Stroke(u * .32f))
                    if (shortcut)
                        drawRoundRect(
                            Color(0x58d7cdff),
                            cornerRadius = CornerRadius(radius),
                            style = Stroke(u * .24f),
                        )
                    val light = night || dark || shortcut || rapid
                    if (filming) {
                        val glow = pulse?.value ?: 1f
                        drawCircle(Color(0xffff294f).copy(alpha = .28f + .6f * glow), w * .47f)
                        drawCircle(Color(0xffffb4bf).copy(alpha = glow), w * .44f,
                            style = Stroke(w * .055f))
                        drawRoundRect(Color.White, Offset(w * .33f, h * .33f),
                            Size(w * .34f, h * .34f), CornerRadius(w * .05f))
                    } else if (text == "录制") {
                        drawCircle(Color.White, w * .29f, style = Stroke(w * .038f))
                        drawCircle(Color(0xffff4658), w * .215f)
                    } else if (text == "横竖屏") {
                        rotationIcon(Color.White)
                    } else if (text == "滤镜") {
                        val ring = Stroke(w * .046f)
                        drawCircle(Color(0xffffa8b7), w * .174f, Offset(w * .5f, h * .365f), style = ring)
                        drawCircle(Color(0xff98d7ff), w * .174f, Offset(w * .366f, h * .592f), style = ring)
                        drawCircle(Color(0xffffdf94), w * .174f, Offset(w * .634f, h * .592f), style = ring)
                    } else if (text == "菜单") {
                        for (dy in -1..1) {
                            val y = h * (.5f + .15f * dy)
                            drawLine(Color.White, Offset(w * .29f, y), Offset(w * .71f, y),
                                strokeWidth = h * .06f, cap = StrokeCap.Round)
                        }
                    } else drawIntoCanvas { canvas ->
                        fun printAt(color: Color, dy: Float) {
                            lettering.color = color.toArgb()
                            canvas.nativeCanvas.drawText(title, w / 2, baseline + dy, lettering)
                        }
                        if (!light) printAt(Color.White, u * .29f)
                        printAt(if (light) Color(0xff161629) else Color(0xff343444), -u * .14f)
                        printAt(if (night) Color(0xffd2d9eb) else if (light) Color.White else Color(0xff575769), 0f)
                    }
                    if (travel > 0) layer(Color.Black.copy(.13f * travel), 0f, 0f)
                }
            }
        }
    )
}

@Composable
internal fun StripHint(raw: String, modifier: Modifier) {
    val message = com.jdjy.feedback.uiText(raw)
    Spacer(modifier.semantics { contentDescription = message }.drawWithCache {
        val h = size.height
        val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            typeface = Typeface.DEFAULT_BOLD
            color = Color.White.toArgb()
            textAlign = Paint.Align.CENTER
            textSize = h * .55f
            val available = (size.width - h).coerceAtLeast(0f)
            if (measureText(message) > available) textSize *= available / measureText(message)
        }
        val baseline = h / 2 - (paint.ascent() + paint.descent()) / 2
        onDrawBehind {
            drawRoundRect(Color(0x9217132b), cornerRadius = CornerRadius(h / 2))
            drawIntoCanvas { it.nativeCanvas.drawText(message, size.width / 2, baseline, paint) }
        }
    })
}

@Composable
internal fun RecordingTimer(seconds: Int, modifier: Modifier) {
    val time = remember(seconds) {
        String.format(java.util.Locale.ROOT, "%02d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60)
    }
    Spacer(modifier.semantics { contentDescription = "录像时长 $time" }.drawWithCache {
        val h = size.height
        val text = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            typeface = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
            color = Color(0xe6ffffff).toArgb()
            textSize = h * .55f
        }
        val baseline = h / 2 - (text.ascent() + text.descent()) / 2
        onDrawBehind {
            drawRoundRect(Color(0x9217132b), cornerRadius = CornerRadius(h / 2))
            drawCircle(Color(0xffff5067), h * .14f, Offset(h * .45f, h / 2))
            drawIntoCanvas { it.nativeCanvas.drawText(time, h * .78f, baseline, text) }
        }
    })
}

@Composable
internal fun MenuAction(label: String, active: Boolean = false, onClick: () -> Unit) {
    ConsoleTile(label, active, Modifier.gameAction().fillMaxWidth().heightIn(min = 46.dp), onClick)
}

@Composable
internal fun ActionList(content: @Composable () -> Unit) {
    GameGrid(content = content)
}

@Composable
internal fun LandscapeMenu(
    title: String, pages: List<String>, selected: Int, select: (Int) -> Unit,
    resume: () -> Unit, library: () -> Unit, covered: Boolean, content: @Composable () -> Unit,
) {
    ConsoleLayout(covered) { portrait ->
        if (portrait) {
            Column(Modifier.fillMaxWidth().padding(14.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp)) {
                BasicText(title, maxLines = 1, overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
                    style = TextStyle(color = ink, fontSize = 17.sp, fontWeight = FontWeight.Bold))
                key(selected) {
                    GameGrid(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()), content)
                }
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                    pages.forEachIndexed { i, name ->
                        Box(Modifier.weight(if (name.length > 3) 1.65f else 1f)
                            .background(if (selected == i) palette.selected else Color.Transparent, RoundedCornerShape(10.dp))
                            .clickable { select(i) }.heightIn(min = 44.dp), contentAlignment = Alignment.Center) {
                            Label(name, 14, if (selected == i) palette.highlight else ink, selected == i)
                        }
                    }
                }
                GameNavigation(resume, library)
            }
            return@ConsoleLayout
        }
        Row(Modifier.fillMaxSize().padding(12.dp),
            horizontalArrangement = Arrangement.spacedBy(16.dp)) {
            Column(Modifier.fillMaxWidth(.23f).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Column(Modifier.weight(1f).verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    pages.forEachIndexed { i, text ->
                        val active = selected == i
                        Box(Modifier.fillMaxWidth().background(if (active) palette.selected else Color.Transparent,
                            RoundedCornerShape(10.dp)).clickable { select(i) }.heightIn(min = 42.dp)
                            .padding(horizontal = 6.dp), contentAlignment = Alignment.Center) {
                            Label(text, 15, if (active) palette.highlight else ink, active)
                        }
                    }
                }
                GameNavigation(resume, library, stacked = true)
            }
            Spacer(Modifier.width(1.dp).fillMaxHeight().background(Color(0x448c87ce)))
            Column(Modifier.weight(1f)) {
                BasicText(title, maxLines = 1, overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
                    style = TextStyle(color = ink, fontSize = 17.sp, fontWeight = FontWeight.Bold))
                Spacer(Modifier.height(10.dp))
                key(selected) {
                    GameGrid(Modifier.verticalScroll(rememberScrollState()), content)
                }
            }
        }
    }
}

@Composable private fun Modifier.consoleSurface() =
    background(Brush.linearGradient(palette.card))

@Composable
internal fun ConsoleDialog(
    onDismissRequest: () -> Unit,
    scrollContent: Boolean = true,
    content: @Composable () -> Unit,
) {
    androidx.compose.ui.window.Dialog(
        onDismissRequest = onDismissRequest,
        properties = androidx.compose.ui.window.DialogProperties(
            usePlatformDefaultWidth = false,
            decorFitsSystemWindows = false,
            dismissOnClickOutside = false,
            dismissOnBackPress = true,
        ),
    ) {
        val window = (LocalView.current.parent as? DialogWindowProvider)?.window
        SideEffect { window?.setDimAmount(0f) }
        ConsoleLayout {
            val area = Modifier.fillMaxWidth().padding(16.dp)
            Box(if (scrollContent) area.verticalScroll(rememberScrollState()) else area,
                contentAlignment = Alignment.Center) {
                content()
            }
        }
    }
}

@Composable
private fun ConsoleLayout(covered: Boolean = false, content: @Composable (portrait: Boolean) -> Unit) {
    BoxWithConstraints(Modifier.fillMaxSize(), contentAlignment = Alignment.BottomCenter) {
        val portrait = maxHeight > maxWidth
        if (portrait) {
            // Only the topmost sheet dims the game. Consume touches outside the panel.
            Spacer(Modifier.fillMaxSize().background(if (covered) Color.Transparent else Color(0x99060918))
                .pointerInput(Unit) {
                    awaitPointerEventScope {
                        while (true) awaitPointerEvent().changes.forEach { it.consume() }
                    }
                })
        }
        val rise = remember(portrait) { Animatable(if (portrait) 1f else 0f) }
        LaunchedEffect(portrait) {
            if (portrait) rise.animateTo(0f, tween(200, easing = FastOutSlowInEasing))
        }
        val surface = if (portrait) Modifier.widthIn(max = 720.dp).fillMaxWidth().heightIn(max = maxHeight * .79f)
            .graphicsLayer {
                translationY = size.height * rise.value
                shape = RoundedCornerShape(topStart = 22.dp, topEnd = 22.dp)
                clip = true
            } else Modifier.fillMaxSize()
        val insets = if (portrait) WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal + WindowInsetsSides.Bottom)
            else WindowInsets.safeDrawing
        Box(surface.consoleSurface().windowInsetsPadding(insets).imePadding(),
            contentAlignment = Alignment.Center) {
            Box(Modifier.widthIn(max = 1120.dp)) { content(portrait) }
        }
    }
}
