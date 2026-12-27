package com.jdjy.rapidgba

import com.jdjy.theme.*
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
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.window.DialogWindowProvider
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
internal fun ConsoleShell() {
    val style=palette
    if (style.finish!="flat") {
        Box(Modifier.fillMaxSize().themeShell(style))
        return
    }
    val shell = style.shell
    Canvas(Modifier.fillMaxSize()) {
        val w = size.width
        val h = size.height
        val u = 3.dp.toPx()
        drawRect(shell)
        drawRect(Color.White.copy(alpha=.4f),size=Size(w,u))
        drawRect(deep.copy(alpha=.3f),Offset(0f,h-u*2),Size(w,u*2))
        if(h>w) {
            val hinge = hingeY(w.toInt(),h.toInt())
            drawRect(deep,Offset(0f,hinge-u),Size(w,u*2))
            drawRect(Color.White.copy(alpha=.4f),Offset(0f,hinge+u),Size(w,u))
        }
    }
}

@Composable
internal fun ConsolePanel(
    modifier: Modifier = Modifier,
    colors: List<Color> = palette.card,
    content: @Composable ColumnScope.() -> Unit,
) {
    Column(
        modifier.fillMaxWidth().plate(colors.first()).padding(14.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
        content = content,
    )
}

@Composable
internal fun ConsoleAction(label: String, active: Boolean = false, onClick: () -> Unit) {
    ConsoleTile(label, active, Modifier, onClick)
}

private val LocalMenuRow = staticCompositionLocalOf { false }

@Composable
internal fun MenuRow(content: @Composable RowScope.() -> Unit) {
    CompositionLocalProvider(LocalMenuRow provides true) {
        Row(Modifier.fillMaxWidth().height(IntrinsicSize.Min),
            horizontalArrangement = Arrangement.spacedBy(8.dp), content = content)
    }
}

@Composable
internal fun RowScope.MenuTile(label: String, active: Boolean = false, onClick: () -> Unit) {
    ConsoleTile(label, active, Modifier.weight(1f).then(if (LocalMenuRow.current) Modifier.fillMaxHeight() else Modifier).heightIn(min = 46.dp), onClick)
}

@Composable
private fun ConsoleTile(label: String, active: Boolean, modifier: Modifier, onClick: () -> Unit) {
    Box(modifier.mintClick(if(active) mint else palette.raised,action=onClick)
        .defaultMinSize(minWidth=38.dp,minHeight=40.dp).padding(horizontal=10.dp,vertical=6.dp),
        contentAlignment=Alignment.Center) {
        Row(verticalAlignment=Alignment.CenterVertically) {
            if(label.length in 2..10 && com.jdjy.theme.ActionMark(label,16)) Spacer(Modifier.width(4.dp))
            if(!com.jdjy.theme.WordArt(label,20)) PixelText(label,14,if(active) deep else ink,strong=displayFace,lines=4)
        }
    }
}

@Composable
internal fun Rocker(mask: Int) {
    if(com.jdjy.theme.ArtControl("方向",240,false,mask)) return
    val style=palette
    val pressedColor=mint
    Canvas(Modifier.fillMaxSize()) {
        val u = size.minDimension / 32
        fun rect(x:Int,y:Int,w:Int,h:Int,c:Color) =
            drawRect(c,Offset(x*u,y*u),Size(w*u,h*u))
        rect(10,0,12,32,deep)
        rect(0,9,32,14,deep)
        val face = if(style.pixel) Color(0xff435269) else style.frame
        rect(11,1,10,28,face)
        rect(1,10,30,10,face)
        rect(11,1,10,1,Color(0xff8295a3))
        if(style.finish=="prism") gem(Offset(16*u,15*u),4*u) else rect(13,12,6,6,deep)
        for(i in 0..3) rotate(90f*i,Offset(16*u,15*u)) {
            val pressed = mask and listOf(64,16,128,32)[i] != 0
            if(pressed) rect(12,2,8,7,deep)
            for(j in 0..2) rect(15-j,4+j,2+j*2,1,if(pressed) pressedColor else Color.White)
        }
    }
}

@Composable
internal fun KeyCap(text: String, mask: Int, down: Boolean) {
    if(com.jdjy.theme.ArtControl(text,mask,down)) return
    val style=palette
    val face = mask == 1 || mask == 2
    val color = when {
        down -> mint
        face -> palette.face
        mask == 1024 || mask == 2048 -> palette.turbo
        !style.pixel && (mask==4 || mask==8) -> style.frame
        !style.pixel -> style.utility
        mask == 4 || mask == 8 -> deep
        else -> Color(0xfffffce5)
    }
    BoxWithConstraints(Modifier.fillMaxSize(),contentAlignment=Alignment.Center) {
        Canvas(Modifier.fillMaxSize()) {
            val u = size.minDimension/20
            val radius = if(face || (!style.pixel && (mask==1024 || mask==2048))) 9*u else if(style.pixel) 2*u else 5*u
            drawRoundRect(if(style.pixel) deep else style.frame,cornerRadius=CornerRadius(radius))
            drawRoundRect(color,Offset(u,if(down) 2*u else u),
                Size(size.width-2*u,size.height-4*u),CornerRadius(radius-u))
            if(!style.pixel && radius<9*u) {
                drawRoundRect(Brush.verticalGradient(listOf(Color.White.copy(.27f),Color.Transparent,Color.Black.copy(.19f))),
                    Offset(u,if(down) 2*u else u),Size(size.width-2*u,size.height-4*u),CornerRadius(radius-u))
                if(style.finish=="prism") {
                    for(side in listOf(-1,1)) {
                        val start=Offset(center.x+side*size.width*.24f,size.height-5*u)
                        drawLine(style.trim,start,start+Offset(-side*3*u,2*u),u)
                    }
                }
            } else if(!style.pixel && radius>=9*u) keyDetail(style,down)
            else drawRect(Color.White.copy(alpha=.45f),Offset(size.width*.32f,3*u),Size(size.width*.36f,u))
        }
        if(text=="横竖屏") Canvas(Modifier.fillMaxSize(.66f).aspectRatio(1f)) { rotationIcon(deep) }
        else {
            val label = if(mask==4 || mask==8) text.uppercase() else mintText(text)
            val width = label.sumOf { if(it.code<128) 6 else 10 } / 10f
            val font = minOf(if(face) 24f else 16f,maxHeight.value*.58f,maxWidth.value*.82f/width.coerceAtLeast(1f))
            BasicText(label,Modifier.offset(y=if(down) 0.dp else (-1).dp),
                style=TextStyle(fontFamily=mintFont,color=if(color==deep || color==style.frame) Color.White else deep,
                    fontSize=font.sp,fontWeight=FontWeight.Bold),maxLines=1)
        }
    }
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
internal fun GameNavigation(resume:()->Unit, library:()->Unit, stacked:Boolean=false) {
    @Composable fun buttons(modifier:Modifier) {
        MintButton("返回游戏库",modifier,fill=palette.raised,action=library)
        MintButton("继续游戏",modifier,"play",mint,resume)
    }
    if(stacked) Column(verticalArrangement=Arrangement.spacedBy(8.dp)) { buttons(Modifier.fillMaxWidth()) }
    else MenuRow { buttons(Modifier.weight(1f).fillMaxHeight()) }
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
                    style = TextStyle(fontFamily=headingFont, color = ink, fontSize = 17.sp, fontWeight = FontWeight.Bold))
                key(selected) {
                    GameGrid(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()), content)
                }
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                    pages.forEachIndexed { i, name ->
                        Box(Modifier.weight(if (name.length > 3) 1.65f else 1f)
                            .background(if (selected == i) palette.selected else Color.Transparent, square)
                            .mintClick(if(palette.artPath!=null) { if(selected==i) palette.selected else panel } else null) { select(i) }.heightIn(min = 44.dp), contentAlignment = Alignment.Center) {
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
                            square).mintClick(if(palette.artPath!=null) { if(selected==i) palette.selected else panel } else null) { select(i) }.heightIn(min = 42.dp)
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
                    style = TextStyle(fontFamily=headingFont, color = ink, fontSize = 17.sp, fontWeight = FontWeight.Bold))
                Spacer(Modifier.height(10.dp))
                key(selected) {
                    GameGrid(Modifier.verticalScroll(rememberScrollState()), content)
                }
            }
        }
    }
}

@Composable private fun Modifier.consoleSurface() =
    themeSurface(palette,panel)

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
        com.jdjy.controller.GuardTvDialog()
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
                shape = RoundedCornerShape(topStart = 5.dp, topEnd = 5.dp)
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
