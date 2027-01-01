package com.jdjy.litebox

import com.jdjy.theme.*
import com.jdjy.stream.scanButton

import com.jdjy.rapidgba.GridToggle
import com.jdjy.rapidgba.LayoutGrid
import com.jdjy.rapidgba.gridStep
import com.jdjy.rapidgba.gridAxis
import com.jdjy.rapidgba.ScreenPlacement
import com.jdjy.rapidgba.ScreenMover
import com.jdjy.rapidgba.rememberScreenPlacement
import com.jdjy.rapidgba.GameNavigation
import com.jdjy.rapidgba.MenuRow
import com.jdjy.rapidgba.MenuAction
import com.jdjy.rapidgba.MenuTile
import com.jdjy.rapidgba.ConsoleDialog
import com.jdjy.rapidgba.ConsolePanel
import com.jdjy.rapidgba.Label
import com.jdjy.rapidgba.SettingRow
import com.jdjy.rapidgba.RecordingSheet
import com.jdjy.rapidgba.RecordingTimer
import com.jdjy.rapidgba.StripHint
import com.jdjy.rapidgba.ink
import com.jdjy.rapidgba.sub
import com.jdjy.rapidgba.panel
import com.jdjy.rapidgba.accent
import com.jdjy.rapidgba.mint
import com.jdjy.rapidgba.palette

import android.Manifest
import android.content.pm.PackageManager
import android.view.MotionEvent
import androidx.activity.compose.*
import androidx.activity.result.contract.ActivityResultContracts.RequestPermission
import androidx.compose.foundation.*
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.*
import androidx.compose.ui.platform.*
import androidx.compose.ui.semantics.*
import androidx.compose.ui.unit.*
import kotlinx.coroutines.delay
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlin.math.*

private val filters = com.jdjy.feedback.DisplayFilters.names
private val layouts = listOf("双屏等大", "上屏优先", "下屏优先", "无缝双屏")
internal data class DsKey(val title: String, val mask: Int, val rect: Rect)

internal class DsGeometry(val width: Float, val height: Float, val mode: Int, positions: Map<String,Offset> = emptyMap(), scale:Float=1f, zoom:Int=0, private val placement: ScreenPlacement? = null, television: Boolean = false, tablet: Boolean = false) {
    val unit = min(width, height / 1.65f)
    val sideBySide = width > height && mode != 3
    val deck = when {
        television -> 0f
        sideBySide -> height * if (tablet) .28f else .36f
        else -> min(unit * .74f, height * if (tablet) .31f else .39f)
    }
    val space = height - deck
    val hinge = unit * .145f
    val sum = (space - hinge - .063f * unit) / .75f
    val joined = mode == 3
    private val equal = joined || mode == 0
    private val gap = unit * .05f
    private val available = width - gap
    private val landscapeMax = min((space - .10f * unit) / .75f, available * if (equal) .5f else .61f)
    val limit = ((if (sideBySide) landscapeMax else min(.93f * width, if (equal) sum / 2 else sum - 256f)) / 256).toInt().coerceAtLeast(0)
    val factor = if (zoom < 0) 0 else if (zoom == 0) limit else min(zoom,limit)
    val big = if (factor > 0) factor * 256f else if (sideBySide) landscapeMax else if (joined) kotlin.math.floor(min(.93f * width, sum * .5f)/4) * 4
              else min(.93f * width, sum * if (mode == 0) .50f else .61f)
    val small = if (sideBySide) min(available - big, big * .74f) else if (factor > 0 && !equal)
        min(((sum-big)/256).toInt(), (factor*.74f).roundToInt().coerceAtLeast(1)) * 256f
        else min(sum - big, big * .74f)
    val w1 = if (mode == 2) small else big
    val w2 = if (mode == 1) small else big
    val start = ((space - hinge - (w1 + w2) * .75f) / 2).let { if(joined) it.roundToInt().toFloat() else it }
    private val left = (width - w1 - gap - w2) / 2
    private fun landscape(x: Float, w: Float): Rect {
        val y = (space - unit * .08f - w * .75f) / 2
        return Rect(x,y,x+w,y+w*.75f)
    }
    private val baseTop = if (sideBySide) landscape(left,w1) else Rect((width-w1)/2, start, (width+w1)/2, start+w1*.75f)
    private val baseBottom = if(sideBySide) landscape(left+w1+gap,w2) else if(joined) baseTop.translate(0f,baseTop.height) else Rect((width-w2)/2, baseTop.bottom+hinge, (width+w2)/2, space-start)
    val screens = Rect(minOf(baseTop.left, baseBottom.left), minOf(baseTop.top, baseBottom.top),
        maxOf(baseTop.right, baseBottom.right), maxOf(baseTop.bottom, baseBottom.bottom)).roundToIntRect()
    private val shift: Offset get() {
        val moved = placement?.place(screens, width.toInt(), height.toInt()) ?: return Offset.Zero
        return Offset((moved.left - screens.left).toFloat(), (moved.top - screens.top).toFloat())
    }
    val top get() = baseTop.translate(shift)
    val bottom get() = baseBottom.translate(shift)
    val stripStart get() = if(sideBySide) space-.09f*unit else if(joined) bottom.bottom else top.bottom
    val keys = buildList {
        if (television) return@buildList
        fun key(t: String, mask: Int, x: Float, y: Float, w: Float, h: Float) {
            val w=min(w*scale,width)
            val h=min(h*scale,deck)
            val at=positions[t]
            val cx = (width*(at?.x ?: x)).coerceIn(w/2,width-w/2)
            val cy = space + (deck*(at?.y ?: y)).coerceIn(h/2,deck-h/2)
            add(DsKey(t,mask,Rect(cx-w/2, cy-h/2, cx+w/2, cy+h/2)))
        }
        // Use the full control strip for the two thumb clusters. Leave the touch LCD unobstructed.
        if (sideBySide) {
            val pad = min(deck * .84f, width * .23f)
            val face = pad * .32f
            val dx = pad * .33f / width
            val dy = pad * .33f / deck
            key("方向",240,.13f,.5f,pad,pad)
            key("X",1024,.87f,.5f-dy,face,face)
            key("Y",2048,.87f-dx,.5f,face,face)
            key("B",2,.87f,.5f+dy,face,face)
            key("A",1,.87f+dx,.5f,face,face)
            fun row(y: Float, vararg actions: Pair<String,Int>) {
                val step = .48f / actions.size
                actions.forEachIndexed { index, (title,mask) ->
                    key(title,mask,.26f + step*(index+.5f),y,width*step*.87f,deck*.26f)
                }
            }
            row(.18f, "L" to 512,"快存" to 0,"切换槽位" to 0,"快读" to 0,"R" to 256)
            row(.5f, "Select" to 4,"菜单" to 0,"Start" to 8)
            row(.82f, "双屏" to 0,"倍速" to 0,"滤镜" to 0,"录制" to 0)
            return@buildList
        }
        val shoulder = deck*.153f
        key("L",512,.15f,.101f,width*.24f,shoulder)
        key("快存",0,.39f,.101f,width*.193f,shoulder)
        key("快读",0,.61f,.101f,width*.193f,shoulder)
        key("R",256,.85f,.101f,width*.24f,shoulder)
        val switch = deck * .14f
        key("切换槽位", 0, .50f, .278f, switch, switch)
        val pad = min(width*.37f, deck*.525f)
        key("方向",240,.216f,.474f,pad,pad)
        val face = pad*.37f
        val dx = pad*.32f/width
        val dy = pad*.32f/deck
        key("X",1024,.784f,.474f-dy,face,face)
        key("Y",2048,.784f-dx,.474f,face,face)
        key("B",2,.784f,.474f+dy,face,face)
        key("A",1,.784f+dx,.474f,face,face)
        key("Select",4,.50f,.435f,width*.16f,deck*.106f)
        key("Start",8,.50f,.600f,width*.16f,deck*.106f)
        val aux = min(width*.14f,deck*.18f)
        for ((i,t) in listOf("菜单","双屏","倍速","滤镜","录制").withIndex())
            key(t,0,.11f + i*.195f,.877f,if (i==2 || i==1) width*.16f else aux,aux)
    }
}

// NDS handles multiple fingers and the stylus on one canvas. Only the
// pointer that started a speed press can finish or cancel its timer.
internal class SpeedPress(private val scope: CoroutineScope) {
    private var owner = -1
    private var timer: Job? = null
    fun down(id: Int, reset: () -> Unit) {
        if (owner != -1) return
        owner = id
        timer = scope.launch {
            delay(android.view.ViewConfiguration.getLongPressTimeout().toLong())
            timer = null
            reset()
        }
    }
    fun up(id: Int): Boolean {
        if (owner != id) return false
        val tap = timer != null
        cancel()
        return tap
    }
    fun cancel() {
        timer?.cancel()
        timer = null
        owner = -1
    }
}

private class DsTouches(scope: CoroutineScope) {
    private val speedPress = SpeedPress(scope)
    private val assigned = mutableMapOf<Int, DsKey>()
    private var stylus = -1
    fun clear() { speedPress.cancel(); assigned.clear(); stylus = -1 }
    fun handle(e: MotionEvent, g: DsGeometry, s: DsSession, action: (String) -> Unit): Boolean {
        val idx = e.actionIndex
        val id = e.getPointerId(idx)
        val at = Offset(e.getX(idx),e.getY(idx))
        if (e.actionMasked == MotionEvent.ACTION_DOWN) clear()
        when (e.actionMasked) {
            MotionEvent.ACTION_CANCEL -> { clear(); s.releaseInput(); return true }
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                if (g.bottom.contains(at) && stylus < 0) stylus = id
                else if (at.y >= g.space) {
                    g.keys.filter { it.rect.inflate(g.deck*.03f).contains(at) }
                        .minByOrNull { (it.rect.center-at).getDistanceSquared() }?.let {
                            assigned[id] = it
                            s.feedback.press()
                            if (it.title == "倍速") speedPress.down(id) {
                                if (s.ready && !s.busy && s.menu.isEmpty()) action("原速")
                            }
                        }
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                if (stylus == id) stylus = -1
                assigned.remove(id)?.let {
                    if (it.title == "倍速" && !speedPress.up(id)) return@let
                    if (it.mask == 0 && it.rect.inflate(g.deck*.04f).contains(at)) action(it.title)
                }
            }
        }
        var mask = 0
        var touch = -1
        for (i in 0 until e.pointerCount) {
            val pointer = e.getPointerId(i)
            val point = Offset(e.getX(i),e.getY(i))
            if (pointer == stylus) {
                val x = ((point.x-g.bottom.left)*256/g.bottom.width).toInt().coerceIn(0,255)
                val y = ((point.y-g.bottom.top)*192/g.bottom.height).toInt().coerceIn(0,191)
                touch = x + y*256
            }
            val key = assigned[pointer] ?: continue
            if (key.title == "倍速" && !key.rect.inflate(g.deck*.04f).contains(point)) {
                speedPress.up(pointer)
                assigned.remove(pointer)
                continue
            }
            if (key.mask == 240) {
                val delta = point - key.rect.center
                val dead = max(key.rect.width*.07f, max(abs(delta.x),abs(delta.y))*.40f)
                if (delta.x > dead) mask = mask or 16
                if (delta.x < -dead) mask = mask or 32
                if (delta.y < -dead) mask = mask or 64
                if (delta.y > dead) mask = mask or 128
            } else if (key.rect.inflate(g.deck*.07f).contains(point)) mask = mask or key.mask
        }
        s.pointerInput(mask, touch)
        return true
    }
}

@Composable
private fun DsOpacity(value: Float, change: (Float) -> Unit) {
    Column {
        Label("按键透明度 · " + ((1-value)*100).roundToInt() + "%",15,ink,true)
        val trackColor=palette.edge
        val fill=mint
        Canvas(Modifier.fillMaxWidth().height(42.dp)
            .pointerInput(Unit) { detectTapGestures { change(1f - .85f*(it.x/size.width).coerceIn(0f,1f)) } }
            .pointerInput(Unit) { detectDragGestures { point,_ ->
                point.consume()
                change(1f - .85f*(point.position.x/size.width).coerceIn(0f,1f))
            } }) {
            val thumb = 10.dp.toPx()
            val x = thumb+(size.width-2*thumb)*(1-value)/.85f
            run {
                val at=Offset(x,center.y)
                drawLine(trackColor,Offset(thumb,center.y),Offset(size.width-thumb,center.y),4.dp.toPx(),StrokeCap.Round)
                drawLine(fill,Offset(thumb,center.y),at,4.dp.toPx(),StrokeCap.Round)
                drawCircle(trackColor,thumb,at)
                drawCircle(fill,thumb*.8f,at)
                drawCircle(Color.White.copy(.55f),thumb*.24f,at-Offset(thumb*.2f,thumb*.25f))
            }
        }
    }
}

@OptIn(ExperimentalComposeUiApi::class)
// The host may supply its own shell and button artwork. Geometry and input stay in the DS runtime.
internal class DsSkin(
    val shell: Color,
    val framed:Boolean,
    val key: @Composable (String, Int, Int, Boolean, Boolean) -> Unit,
)

@Composable
internal fun DsGame(
    s: DsSession,
    defaultZoom: Int = 0,
    skin: DsSkin? = null,
    television: Boolean = false,
    overlay: @Composable (List<IntRect>) -> Unit = {},
) {
    val context = LocalContext.current
    val prefs = context.dsPrefs
    val density = LocalDensity.current
    var zoom by remember { mutableIntStateOf(prefs.getInt("screenZoom",defaultZoom)) }
    var viewport by remember { mutableStateOf(IntSize.Zero) }
    var mode by remember { mutableIntStateOf(prefs.getInt("layout",0)) }
    var buttonScale by remember { mutableFloatStateOf(prefs.getFloat("buttonScale",1f)) }
    var alpha by remember { mutableFloatStateOf(prefs.getFloat("alpha",1f)) }
    var flat by remember { mutableStateOf(prefs.getBoolean("flat",false)) }
    val touchScope = rememberCoroutineScope()
    val touches = remember(s) { DsTouches(touchScope) }
    DisposableEffect(touches,s.menu,s.busy,s.ready) {
        onDispose { touches.clear() }
    }
    var moving by remember { mutableStateOf("") }
    val screen = LocalConfiguration.current
    val keyPrefix = if (screen.screenWidthDp > screen.screenHeightDp && mode != 3) "wide.key" else "key"
    var positions by remember(keyPrefix) {
        mutableStateOf(DsGeometry(720f,1440f,0).keys.mapNotNull { key ->
            val name=key.title
            if(prefs.contains("$keyPrefix.$name.x")) name to Offset(prefs.getFloat("$keyPrefix.$name.x",.5f),prefs.getFloat("$keyPrefix.$name.y",.5f)) else null
        }.toMap())
    }
    var held by remember { mutableIntStateOf(0) }
    val texture = remember(s.image) { s.image.asImageBitmap() }
    val mic = rememberLauncherForActivityResult(RequestPermission()) { ok ->
        s.microphone = ok
        if (!ok) android.widget.Toast.makeText(context,com.jdjy.feedback.uiText("未开启麦克风，仍会录制游戏原声"),android.widget.Toast.LENGTH_SHORT).show()
    }
    var incomingSave by remember { mutableStateOf<android.net.Uri?>(null) }
    val savePicker = rememberLauncherForActivityResult(
        androidx.activity.result.contract.ActivityResultContracts.OpenDocument()
    ) { incomingSave = it }
    val exporter = rememberLauncherForActivityResult(
        androidx.activity.result.contract.ActivityResultContracts.CreateDocument("application/octet-stream")
    ) { uri -> if (uri != null) s.exportSave(uri) }
    fun switchLayout(i: Int) {
        mode = i
        prefs.edit().putInt("layout",mode).apply()
        s.hint = layouts[i]
    }
    fun setFilter(i: Int) {
        s.filter = i
        prefs.edit().putInt("displayFilter",i).apply()
        s.hint = "滤镜 · " + filters[i]
    }
    val tools=s.tools
    fun show(panel: String) { tools.tool=""; s.controls.clear(); s.releaseInput(); touches.clear(); held = 0; s.menu = panel }
    fun shortcut(title: String) {
        when (title) {
            "菜单" -> show("菜单")
            "切换槽位" -> {
                s.slot = com.jdjy.feedback.nextSlot(s.slot)
                s.hint = "即时存档 · 槽位 ${s.slot}"
            }
            "快存" -> s.request(DsAction.SAVE)
            "快读" -> s.request(DsAction.LOAD)
            "录制" -> show("录制")
            "滤镜" -> setFilter((s.filter+1)%filters.size)
            "双屏" -> switchLayout((mode+1)%layouts.size)
            "原速" -> { s.speed = 1; s.hint = "1×" }
            "倍速" -> s.speed = if (s.speed >= 8) 1 else s.speed*2
        }
    }
    LaunchedEffect(s.hint,s.ready) {
        if (s.ready && s.hint.isNotEmpty()) { delay(1900); s.hint = "" }
    }
    BackHandler {
        if (!s.busy && s.ready) show(if (s.menu.isEmpty()) "菜单" else "")
    }
    val castAction=s.cast.scanButton({show("")},{show("菜单")})
    LaunchedEffect(s, s.ready) {
        if (television || !s.ready) return@LaunchedEffect
        val intent = s.cast.activity.intent
        val code = intent.getStringExtra(com.jdjy.stream.STREAM_CODE) ?: return@LaunchedEffect
        intent.removeExtra(com.jdjy.stream.STREAM_CODE)
        s.cast.connect(code, { show("") }, { show("菜单") })
    }
    val track=tools.macros.track
    com.jdjy.controller.WatchPads(s.controls)
    val dock=s.menu.isEmpty() && (track.capturing || track.items.any{it.visible} || track.playing>=0)
    BoxWithConstraints(Modifier.fillMaxSize().background(skin?.shell ?: Color(0xff182439)).displayCutoutPadding().padding(bottom=if(dock)48.dp else 0.dp).onSizeChanged { viewport = it }) {
        val tablet = minOf(maxWidth, maxHeight) >= 600.dp
        val placement = rememberScreenPlacement(if (television) "nds.tv.$mode" else "nds.$mode", constraints.maxHeight > constraints.maxWidth)
        val g = remember(constraints,mode,positions,buttonScale,zoom,placement,tablet,television) {
            DsGeometry(constraints.maxWidth.toFloat(),constraints.maxHeight.toFloat(),mode,positions,buttonScale,zoom,placement,television,tablet)
        }
        var moveScreen by remember(s.menu) { mutableStateOf(false) }
        val step = gridStep(s.menu == "布局" && placement.snap)
        var grab by remember { mutableStateOf(Offset.Zero) }
        fun box(rect: Rect) = Modifier.offset { IntOffset(rect.left.roundToInt(),rect.top.roundToInt()) }
            .size(with(density) { rect.width.toDp() }, with(density) { rect.height.toDp() })
        val style=com.jdjy.rapidgba.palette
        val lcd=LocalArtwork.current["frame_lcd"]
        if (skin?.framed != false) {
            val pivot = if (g.sideBySide || g.joined) g.space else g.stripStart + g.hinge * .742f
            HandheldCase(style, g.top, pivot, g.bottom, g.joined)
        }
        Canvas(Modifier.fillMaxSize().pointerInteropFilter { e ->
            if(s.menu=="布局"){
                val pt=Offset(e.x,e.y)
                when(e.actionMasked){
                    MotionEvent.ACTION_DOWN -> {
                        val key = g.keys.lastOrNull { it.rect.contains(pt) }
                        moving = key?.title.orEmpty()
                        grab = key?.rect?.center?.minus(pt) ?: Offset.Zero
                    }
                    MotionEvent.ACTION_MOVE -> g.keys.firstOrNull { it.title == moving }?.rect?.let { rect ->
                        val raw = pt + grab
                        val x = gridAxis(raw.x, g.width/2, step, rect.width/2, g.width - rect.width/2)
                        val y = gridAxis(raw.y, g.height/2, step, g.space + rect.height/2, g.height - rect.height/2)
                        positions = positions + (moving to Offset(x / g.width, (y - g.space) / g.deck))
                    }
                    MotionEvent.ACTION_UP,MotionEvent.ACTION_CANCEL -> {
                        positions[moving]?.let{prefs.edit().putFloat("$keyPrefix.$moving.x",it.x).putFloat("$keyPrefix.$moving.y",it.y).apply()}
                        moving=""
                    }
                }
                true
            } else if (!s.ready || s.busy || s.menu.isNotEmpty()) true else {
                touches.handle(e,g,s,::shortcut)
                held = s.keys.get()
                true
            }
        }) {
            val u = g.unit/100
            for ((index,r) in listOf(g.top,g.bottom).withIndex()) {
                if (skin?.framed!=false && (!g.joined || index == 0)) {
                    val frame = if (g.joined) Rect(g.top.topLeft,g.bottom.bottomRight) else r
                    val border = frame.inflate(minOf(1.2f*u,style.outset.dp.toPx()))
                    if(lcd!=null) drawImage(lcd,dstOffset=IntOffset(border.left.roundToInt(),border.top.roundToInt()),
                        dstSize=IntSize(border.width.roundToInt(),border.height.roundToInt()))
                    else {
                    drawRoundRect(style.frame,border.topLeft,border.size,CornerRadius(1.2f*u))
                    drawRoundRect(style.trim,border.topLeft,border.size,CornerRadius(1.2f*u),style=Stroke(.18f*u))
                    }
                }
                drawRect(Color.Black,r.topLeft,r.size)
                if (s.frame > 0) {
                    drawImage(texture,IntOffset(0,index*texture.height/2),IntSize(texture.width,texture.height/2),
                        IntOffset(r.left.roundToInt(),r.top.roundToInt()),IntSize(r.width.roundToInt(),r.height.roundToInt()),
                        filterQuality = if (com.jdjy.feedback.DisplayFilters.smooth(s.filter)) FilterQuality.Low else FilterQuality.None)
                }
            }
            val t = s.touch.get()
            if (t >= 0) drawCircle(Color(0xccffffff),1.4f*u,Offset(g.bottom.left+(t%256)*g.bottom.width/256,
                g.bottom.top+(t/256)*g.bottom.height/192),style=Stroke(.35f*u))
        }
        overlay(listOf(g.top, g.bottom).map { it.roundToIntRect() })
        val infoTop = g.stripStart + g.unit*.019f
        val barH = g.unit*.063f
        val hint = if (s.busy) "正在处理…" else s.hint
        val timerX = if (hint.isEmpty()) .375f else .08f
        if (s.recording) RecordingTimer(s.seconds,box(Rect(g.width*timerX,infoTop,g.width*(timerX+.25f),infoTop+barH)))
        if (hint.isNotEmpty()) {
            val mid = g.width * if (s.recording) .62f else .5f
            StripHint(hint,box(Rect(mid-g.unit*.235f,infoTop,mid+g.unit*.235f,infoTop+barH)))
        }
        if (!moveScreen) LayoutGrid(step)
        for (key in g.keys) {
            val down = key.mask != 0 && (held or s.hardware.get()) and key.mask != 0
            val title = when (key.title) {
                "倍速" -> s.speed.toString()+"X"
                "录制" -> if (s.recording) "停止录制" else "录制"
                else -> key.title
            }
            val visual = if (key.mask >= 1024) 1 else key.mask
            Box(box(key.rect).alpha(if (down) 1f else alpha)
                .keyWell(style, visual, !flat && skin?.framed != false).semantics {
                contentDescription = key.title
                if (key.mask == 0) onClick { shortcut(key.title); true }
            }) {
                if (key.title == "切换槽位") com.jdjy.feedback.SlotButton(s.slot, down, flat)
                else if (skin != null) skin.key(title,visual,held,down,flat)
                else if (flat) FlatControl(title,visual,held,down)
                else if (key.mask == 240) Rocker(held)
                else KeyCap(title,visual,down)
            }
        }
        if(s.menu=="布局" && moveScreen) {
            ScreenMover(placement, g.screens, constraints.maxWidth, constraints.maxHeight) { moveScreen = false }
        } else if(s.menu=="布局")Row(Modifier.align(Alignment.TopCenter).background(panel).horizontalScroll(rememberScrollState()),
            verticalAlignment = Alignment.CenterVertically) {
            Label("移动画面",14,accent,true,Modifier.clickable { moveScreen = true }.padding(12.dp))
            GridToggle(placement)
            Label("重置",14,ink,true,Modifier.clickable{
                prefs.edit().apply{positions.keys.forEach{remove("$keyPrefix.$it.x");remove("$keyPrefix.$it.y")}}.apply()
                positions=emptyMap()
            }.padding(12.dp))
            Label("完成",14,accent,true,Modifier.clickable{show("菜单")}.padding(12.dp))
        }
    }
    if(dock) BoxWithConstraints(Modifier.fillMaxSize().displayCutoutPadding()) {
        val height=with(density){48.dp.roundToPx()}
        com.jdjy.feedback.MacroOverlay(tools.macros,com.jdjy.feedback.MacroDock(constraints.maxHeight-height,height)){
            track.stop();show("菜单");tools.tool="按键宏"
        }
    }
    if (s.menu=="映射") com.jdjy.controller.MappingDialog(s.controls,{show("菜单")}) {
        show("菜单")
        tools.tool="按键宏"
    } else if (s.menu=="录制") {
        RecordingSheet({ show("") }, { s.request(DsAction.ZIP) },
            { shell -> s.request(if(shell) DsAction.SHELL else DsAction.SCREEN) }, s.recording, actions = {
            MenuRow {
                MenuTile("继续游戏") { show("") }
                if(s.recording) MenuTile("停止录制",true) { s.request(DsAction.STOP) }
                else MenuTile("开始录制",true) { s.request(DsAction.RECORD) }
            }
            MenuAction("返回游戏库") { s.request(DsAction.EXIT) }
        }) {
            Label("录制与分享",18,ink,true)
            if(!s.recording) {
                SettingRow("录制麦克风","游戏原声始终录制",s.microphone) {
                    if (s.microphone) s.microphone = false
                    else if (context.checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED)
                        s.microphone = true
                    else mic.launch(Manifest.permission.RECORD_AUDIO)
                }
                SettingRow("带壳录像","关闭时仅录制上下屏",s.recordShell) {
                    s.recordShell = !s.recordShell
                    prefs.edit().putBoolean("recordShell",s.recordShell).apply()
                }
                SettingRow("显示按键操作","在录像中显示按下的按键",s.inputs) {
                    s.inputs = !s.inputs
                    prefs.edit().putBoolean("inputs",s.inputs).apply()
                }
            }
        }
    } else if (s.menu.isNotEmpty() && s.menu!="布局") ConsoleDialog(onDismissRequest = { show("") }, scrollContent = false) {
        ConsolePanel {
            if(tools.tool.isNotEmpty()) {
                Box(Modifier.weight(1f,fill=false)) {
                    com.jdjy.feedback.GbaToolPanel(tools,s.game.stem,{show("")},{h,data->DsCore.restore(h,data)},{h->DsCore.dump(h,true)})
                }
            } else key(s.menu) {
                com.jdjy.feedback.GameGrid(Modifier.weight(1f, fill=false).verticalScroll(rememberScrollState())) {
            when (s.menu) {
                "显示" -> {
                    Label("屏幕布局",16,ink,true)
                    layouts.indices.chunked(2).forEach { pair ->
                        MenuRow {
                            pair.forEach { i -> MenuTile(layouts[i],mode==i) { switchLayout(i) } }
                        }
                    }
                    val limit = DsGeometry(viewport.width.toFloat(),viewport.height.toFloat(),mode,
                        television=television, tablet=minOf(viewport.width,viewport.height) >= with(density){600.dp.roundToPx()}).limit
                    Label("画面缩放",16,ink,true)
                    val selected = if (limit == 0) -1 else min(zoom,limit)
                    (-1..(if (limit == 0) -1 else limit)).chunked(2).forEach { pair ->
                        MenuRow {
                            pair.forEach { i ->
                                val name = when (i) {
                                    -1 -> "等比最大"
                                    0 -> "自动最大 · ${limit}×"
                                    else -> "${i}×"
                                }
                                MenuTile(name, selected == i) {
                                    zoom = i
                                    prefs.edit().putInt("screenZoom",i).apply()
                                }
                            }
                        }
                    }
                    Label("滤镜",16,ink,true)
                    for(pair in filters.indices.chunked(2)) MenuRow {
                        pair.forEach { i -> MenuTile(filters[i],s.filter==i) { setFilter(i) } }
                    }
                    Label("按键样式",16,ink,true)
                    MenuRow {
                        listOf("拟物","扁平").forEachIndexed { i,t ->
                            MenuTile(t,flat == (i==1)) { flat = i==1; prefs.edit().putBoolean("flat",flat).apply() }
                        }
                    }
                    Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.Center) {
                        for (t in listOf("A","B","X","Y")) Box(Modifier.size(48.dp).padding(4.dp).alpha(alpha)) {
                            if (skin != null) skin.key(t,1,0,false,flat)
                            else if (flat) FlatControl(t,1,0,false) else KeyCap(t,1,false)
                        }
                    }
                    Label("按键大小",16,ink,true)
                    MenuRow {
                        for(size in listOf(75,85,100,110))MenuTile("$size%",buttonScale==size/100f){
                            buttonScale=size/100f
                            prefs.edit().putFloat("buttonScale",buttonScale).apply()
                        }
                    }
                    if(s.feedback.available){
                        SettingRow("按键震动","触摸虚拟按键时震动",s.feedback.keys){s.feedback.toggleKeys()}
                        if(s.feedback.keys)com.jdjy.feedback.StrengthControl(s.feedback)
                    }
                    if (!television) MenuAction("调整触控布局"){show("布局")}
                    for((bit,name) in listOf(1 to "A",2 to "B")) SettingRow("按住 $name 连发","按住持续触发，松开停止",s.rapid and bit!=0){
                        s.rapid=s.rapid xor bit
                        prefs.edit().putInt("rapid",s.rapid).apply()
                    }
                    DsOpacity(alpha) { alpha = it; prefs.edit().putFloat("alpha",it).apply() }
                    MenuAction("恢复默认") { alpha=1f; flat=false; switchLayout(0); setFilter(0)
                        prefs.edit().remove("alpha").remove("flat").apply() }
                }
                "复位" -> {
                    Label("确认复位？未保存的游戏进度将丢失。",16,ink,true)
                    MenuAction("确认复位") { s.request(DsAction.RESET) }
                    MenuAction("取消") { show("菜单") }
                }
                else -> {
                    Label(s.game.stem,17,ink,true)
                    Label("游戏倍速",14,accent,true)
                    MenuRow {
                        for (n in listOf(1,2,4,8)) MenuTile(n.toString()+"X", s.speed==n) { s.speed=n }
                    }
                    Label("即时存档 · 槽位 " + s.slot,14,accent,true)
                    val previewSlot=s.slot
                    if(previewSlot in s.slots)
                        com.jdjy.rapidgba.SlotImage(s.game.uri,previewSlot,s.previewRevision,"槽位 $previewSlot") { s.previewState(previewSlot) }
                    for (row in (1..com.jdjy.feedback.SLOT_COUNT).chunked(3)) MenuRow {
                        for (n in row) MenuTile("$n · "+if(n in s.slots) "有档" else "空",s.slot==n) { s.slot=n }
                    }
                    MenuRow {
                        MenuTile("保存") { s.request(DsAction.SAVE) }
                        MenuTile("读取") { s.request(DsAction.LOAD) }
                    }
                    MenuRow {
                        MenuTile("导入 .sav") { savePicker.launch(arrayOf("*/*")) }
                        MenuTile("导出 .sav") { exporter.launch(s.game.stem + ".sav") }
                    }
                    if (!television && !s.recording) MenuAction("扫码串流") { castAction() }
                    MenuAction("静音 · "+if(s.muted) "开" else "关",s.muted) {
                        s.muted = !s.muted; prefs.edit().putBoolean("muted",s.muted).apply()
                    }
                    for(tool in listOf("金手指","按键宏","游戏倒带")) {
                        if(!s.recording || tool!="游戏倒带")MenuAction(tool){tools.tool=tool}
                    }
                    if (skin != null) {
                        var autoSave by remember { mutableStateOf(prefs.getBoolean("autoSave",false)) }
                        var autoRead by remember { mutableStateOf(prefs.getBoolean("auto",true)) }
                        MenuAction("自动存档 · "+if(autoSave) "开" else "关",autoSave) {
                            autoSave = !autoSave
                            prefs.edit().putBoolean("autoSave",autoSave).apply()
                        }
                        MenuAction("自动读档 · "+if(autoRead) "开" else "关",autoRead) {
                            autoRead = !autoRead
                            prefs.edit().putBoolean("auto",autoRead).apply()
                        }
                    }
                    MenuAction("手柄与键盘映射") { show("映射") }
                    MenuAction("屏幕与按键") { show("显示") }
                    MenuAction("录制与分享") { show("录制") }
                    MenuAction("复位") { show("复位") }
                }
            }
                }
            }
            GameNavigation({ show("") },{ s.request(DsAction.EXIT) })
        }
    }
    if (s.cast.active) com.jdjy.stream.SourcePanel(s.cast)
    incomingSave?.let { source ->
        ConsoleDialog(onDismissRequest = { incomingSave = null }) {
            ConsolePanel {
                Label("导入后返回游戏库，下次启动时再读取存档。", 15, accent, true)
                MenuAction("取消") { incomingSave = null }
                MenuAction("确认导入") { incomingSave = null; s.importSave(source) }
            }
        }
    }
}
