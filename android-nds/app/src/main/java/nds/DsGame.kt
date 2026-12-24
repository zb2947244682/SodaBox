package com.jdjy.litebox

import com.jdjy.feedback.GameNavigation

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
import kotlin.math.*

private val filters = com.jdjy.feedback.DisplayFilters.names
private val layouts = listOf("双屏等大", "上屏优先", "下屏优先", "无缝双屏")
internal data class DsKey(val title: String, val mask: Int, val rect: Rect)

internal class DsGeometry(val width: Float, val height: Float, val mode: Int, positions: Map<String,Offset> = emptyMap(), scale:Float=1f, zoom:Int=0) {
    val unit = min(width, height / 1.65f)
    val deck = min(unit * .74f, height * .39f)
    val space = height - deck
    val hinge = unit * .145f
    val sum = (space - hinge - .063f * unit) / .75f
    val joined = mode == 3
    private val equal = joined || mode == 0
    val limit = (min(.93f * width, if (equal) sum / 2 else sum - 256f) / 256).toInt().coerceAtLeast(0)
    val factor = if (zoom < 0) 0 else if (zoom == 0) limit else min(zoom,limit)
    val big = if (factor > 0) factor * 256f else if (joined) kotlin.math.floor(min(.93f * width, sum * .5f)/4) * 4
              else min(.93f * width, sum * if (mode == 0) .50f else .61f)
    val small = if (factor > 0 && !equal)
        min(((sum-big)/256).toInt(), (factor*.74f).roundToInt().coerceAtLeast(1)) * 256f
        else min(sum - big, big * .74f)
    val w1 = if (mode == 2) small else big
    val w2 = if (mode == 1) small else big
    val start = ((space - hinge - (w1 + w2) * .75f) / 2).let { if(joined) it.roundToInt().toFloat() else it }
    val top = Rect((width-w1)/2, start, (width+w1)/2, start+w1*.75f)
    val bottom = if(joined) top.translate(0f,top.height) else Rect((width-w2)/2, top.bottom+hinge, (width+w2)/2, space-start)
    val stripStart = if(joined) bottom.bottom else top.bottom
    val keys = buildList {
        fun key(t: String, mask: Int, x: Float, y: Float, w: Float, h: Float) {
            val w=w*scale
            val h=h*scale
            val at=positions[t]
            val cx = (width*(at?.x ?: x)).coerceIn(w/2,width-w/2)
            val cy = space + (deck*(at?.y ?: y)).coerceIn(h/2,deck-h/2)
            add(DsKey(t,mask,Rect(cx-w/2, cy-h/2, cx+w/2, cy+h/2)))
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

private class DsTouches {
    private val assigned = mutableMapOf<Int, DsKey>()
    private var stylus = -1
    fun clear() { assigned.clear(); stylus = -1 }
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
                        .minByOrNull { (it.rect.center-at).getDistanceSquared() }?.let { assigned[id] = it; s.feedback.press() }
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                if (stylus == id) stylus = -1
                assigned.remove(id)?.let {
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
        Canvas(Modifier.fillMaxWidth().height(42.dp)
            .pointerInput(Unit) { detectTapGestures { change(1f - .85f*(it.x/size.width).coerceIn(0f,1f)) } }
            .pointerInput(Unit) { detectDragGestures { point,_ ->
                point.consume()
                change(1f - .85f*(point.position.x/size.width).coerceIn(0f,1f))
            } }) {
            val thumb = 10.dp.toPx()
            val x = thumb+(size.width-2*thumb)*(1-value)/.85f
            drawLine(Color(0xff565077),Offset(thumb,center.y),Offset(size.width-thumb,center.y),6.dp.toPx(),StrokeCap.Round)
            drawLine(accent,Offset(thumb,center.y),Offset(x,center.y),6.dp.toPx(),StrokeCap.Round)
            drawCircle(Color.White,thumb,Offset(x,center.y))
        }
    }
}

@OptIn(ExperimentalComposeUiApi::class)
@Composable
internal fun DsGame(s: DsSession) {
    val context = LocalContext.current
    val prefs = context.dsPrefs
    val density = LocalDensity.current
    var zoom by remember { mutableIntStateOf(prefs.getInt("screenZoom",0)) }
    var viewport by remember { mutableStateOf(IntSize.Zero) }
    var mode by remember { mutableIntStateOf(prefs.getInt("layout",0)) }
    var buttonScale by remember { mutableFloatStateOf(prefs.getFloat("buttonScale",1f)) }
    var alpha by remember { mutableFloatStateOf(prefs.getFloat("alpha",1f)) }
    var flat by remember { mutableStateOf(prefs.getBoolean("flat",false)) }
    val touches = remember { DsTouches() }
    var moving by remember { mutableStateOf("") }
    var positions by remember {
        mutableStateOf(DsGeometry(720f,1440f,0).keys.mapNotNull { key ->
            val name=key.title
            if(prefs.contains("key.$name.x")) name to Offset(prefs.getFloat("key.$name.x",.5f),prefs.getFloat("key.$name.y",.5f)) else null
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
            "倍速" -> s.speed = if (s.speed >= 8) 1 else s.speed*2
        }
    }
    LaunchedEffect(s.hint,s.ready) {
        if (s.ready && s.hint.isNotEmpty()) { delay(1900); s.hint = "" }
    }
    BackHandler {
        if (!s.busy && s.ready) show(if (s.menu.isEmpty()) "菜单" else "")
    }
    val track=tools.macros.track
    val dock=s.menu.isEmpty() && (track.capturing || track.items.any{it.visible} || track.playing>=0)
    BoxWithConstraints(Modifier.fillMaxSize().background(Color(0xff182439)).displayCutoutPadding().padding(bottom=if(dock)48.dp else 0.dp).onSizeChanged { viewport = it }) {
        val g = remember(constraints,mode,positions,buttonScale,zoom) { DsGeometry(constraints.maxWidth.toFloat(),constraints.maxHeight.toFloat(),mode,positions,buttonScale,zoom) }
        fun box(rect: Rect) = Modifier.offset { IntOffset(rect.left.roundToInt(),rect.top.roundToInt()) }
            .size(with(density) { rect.width.toDp() }, with(density) { rect.height.toDp() })
        Canvas(Modifier.fillMaxSize().pointerInteropFilter { e ->
            if(s.menu=="布局"){
                val pt=Offset(e.x,e.y)
                when(e.actionMasked){
                    MotionEvent.ACTION_DOWN -> moving=g.keys.lastOrNull{it.rect.contains(pt)}?.title.orEmpty()
                    MotionEvent.ACTION_MOVE -> if(moving.isNotEmpty())
                        positions=positions+(moving to Offset((pt.x/g.width).coerceIn(0f,1f),((pt.y-g.space)/g.deck).coerceIn(0f,1f)))
                    MotionEvent.ACTION_UP,MotionEvent.ACTION_CANCEL -> {
                        positions[moving]?.let{prefs.edit().putFloat("key.$moving.x",it.x).putFloat("key.$moving.y",it.y).apply()}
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
            val axis = g.stripStart + g.hinge*.742f
            val body = Brush.linearGradient(listOf(Color(0xffbcd7e5),Color(0xff83a7c2),Color(0xff56779a)))
            drawRoundRect(body, size = Size(size.width,axis),cornerRadius = CornerRadius(4*u))
            drawRoundRect(body,Offset(0f,axis),Size(size.width,size.height-axis),CornerRadius(4*u))
            val steel = Brush.verticalGradient(listOf(Color(0xff203549),Color(0xffc3dcee),Color(0xff658aa6),Color(0xff344b64)),
                axis-1.8f*u,axis+1.8f*u)
            for ((left,right) in listOf(0f to .19f,.194f to .806f,.81f to 1f))
                drawRoundRect(steel,Offset(size.width*left,axis-1.8f*u),Size(size.width*(right-left),3.6f*u),CornerRadius(.7f*u))
            drawCircle(Color(0xff61ffc2),.62f*u,Offset(size.width*.91f,axis))
            drawCircle(Color(0xffffde85),.62f*u,Offset(size.width*.938f,axis))
            for ((index,r) in listOf(g.top,g.bottom).withIndex()) {
                if (!g.joined || index == 0) {
                    val frame = if (g.joined) Rect(g.top.topLeft,g.bottom.bottomRight) else r
                    val border = frame.inflate(1.2f*u)
                    drawRoundRect(Color(0xff111d2a),border.topLeft,border.size,CornerRadius(1.2f*u))
                    drawRoundRect(Color(0xffd3eaf6),border.topLeft,border.size,CornerRadius(1.2f*u),style=Stroke(.18f*u))
                }
                drawRect(Color.Black,r.topLeft,r.size)
                if (s.frame > 0) {
                    drawImage(texture,IntOffset(0,index*texture.height/2),IntSize(texture.width,texture.height/2),
                        IntOffset(r.left.roundToInt(),r.top.roundToInt()),IntSize(r.width.roundToInt(),r.height.roundToInt()),
                        filterQuality = if (com.jdjy.feedback.DisplayFilters.smooth(s.filter)) FilterQuality.Low else FilterQuality.None)
                }
                if (r.left > 6*u) for (x in listOf(r.left*.48f,size.width-r.left*.48f)) {
                    for (i in -1..1) for (j in -2..2) drawCircle(Color(0x9931465b),.34f*u,Offset(x+i*1.15f*u,r.center.y+j*1.2f*u))
                }
            }
            val t = s.touch.get()
            if (t >= 0) drawCircle(Color(0xccffffff),1.4f*u,Offset(g.bottom.left+(t%256)*g.bottom.width/256,
                g.bottom.top+(t/256)*g.bottom.height/192),style=Stroke(.35f*u))
        }
        val infoTop = g.stripStart + g.unit*.019f
        val barH = g.unit*.063f
        val hint = if (s.busy) "正在处理…" else s.hint
        val timerX = if (hint.isEmpty()) .375f else .08f
        if (s.recording) RecordingTimer(s.seconds,box(Rect(g.width*timerX,infoTop,g.width*(timerX+.25f),infoTop+barH)))
        if (hint.isNotEmpty()) {
            val mid = g.width * if (s.recording) .62f else .5f
            StripHint(hint,box(Rect(mid-g.unit*.235f,infoTop,mid+g.unit*.235f,infoTop+barH)))
        }
        for (key in g.keys) {
            val down = key.mask != 0 && (held or s.hardware.get()) and key.mask != 0
            val title = when (key.title) {
                "倍速" -> s.speed.toString()+"X"
                "录制" -> if (s.recording) "停止录制" else "录制"
                else -> key.title
            }
            val visual = if (key.mask >= 1024) 1 else key.mask
            Box(box(key.rect).alpha(if (down) 1f else alpha).semantics {
                contentDescription = key.title
                if (key.mask == 0) onClick { shortcut(key.title); true }
            }) {
                if (key.title == "切换槽位") com.jdjy.feedback.SlotButton(s.slot, down, flat)
                else if (flat) FlatControl(title,visual,held,down)
                else if (key.mask == 240) Rocker(held)
                else KeyCap(title,visual,down)
            }
        }
        if(s.menu=="布局")Row(Modifier.align(Alignment.TopCenter).background(panel)){
            Label("拖动按键调整",14,sub,m=Modifier.padding(12.dp))
            Label("重置",14,ink,true,Modifier.clickable{
                prefs.edit().apply{positions.keys.forEach{remove("key.$it.x");remove("key.$it.y")}}.apply()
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
    if (s.menu.isNotEmpty() && s.menu!="布局") ConsoleDialog(onDismissRequest = { show("") }, scrollContent = false) {
        ConsolePanel {
            if(tools.tool.isNotEmpty()) {
                Box(Modifier.weight(1f,fill=false)) {
                    com.jdjy.feedback.GbaToolPanel(tools,s.game.stem,{show("")},{h,data->DsCore.restore(h,data)},{h->DsCore.dump(h,true)})
                }
            } else key(s.menu) {
                com.jdjy.feedback.GameGrid(Modifier.weight(1f, fill=false).verticalScroll(rememberScrollState())) {
            when (s.menu) {
                "映射" -> DsMapping(s.controls){show("菜单")}
                "录制" -> {
                    Label("录制与分享",18,ink,true)
                    if (s.recording) MenuAction("停止录制",true) { s.request(DsAction.STOP) }
                    else {
                        MenuAction("开始录制",true) { s.request(DsAction.RECORD) }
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
                    MenuAction("截屏分享") { s.request(DsAction.SCREEN) }
                    MenuAction("带壳截屏分享") { s.request(DsAction.SHELL) }
                    MenuAction(if (s.recording) "停止并分享 ZIP" else "分享 ZIP") { s.request(DsAction.ZIP) }
                }
                "显示" -> {
                    Label("屏幕布局",16,ink,true)
                    layouts.indices.chunked(2).forEach { pair ->
                        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                            pair.forEach { i -> MenuTile(layouts[i],mode==i) { switchLayout(i) } }
                        }
                    }
                    val limit = DsGeometry(viewport.width.toFloat(),viewport.height.toFloat(),mode).limit
                    Label("画面缩放",16,ink,true)
                    val selected = if (limit == 0) -1 else min(zoom,limit)
                    (-1..(if (limit == 0) -1 else limit)).chunked(2).forEach { pair ->
                        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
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
                    for(pair in filters.indices.chunked(2)) Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        pair.forEach { i -> MenuTile(filters[i],s.filter==i) { setFilter(i) } }
                    }
                    Label("按键样式",16,ink,true)
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        listOf("拟物","扁平").forEachIndexed { i,t ->
                            MenuTile(t,flat == (i==1)) { flat = i==1; prefs.edit().putBoolean("flat",flat).apply() }
                        }
                    }
                    Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.Center) {
                        for (t in listOf("A","B","X","Y")) Box(Modifier.size(48.dp).padding(4.dp).alpha(alpha)) {
                            if (flat) FlatControl(t,1,0,false) else KeyCap(t,1,false)
                        }
                    }
                    Label("按键大小",16,ink,true)
                    Row(horizontalArrangement=Arrangement.spacedBy(6.dp)) {
                        for(size in listOf(75,85,100,110))MenuTile("$size%",buttonScale==size/100f){
                            buttonScale=size/100f
                            prefs.edit().putFloat("buttonScale",buttonScale).apply()
                        }
                    }
                    if(s.feedback.available){
                        SettingRow("按键震动","触摸虚拟按键时震动",s.feedback.keys){s.feedback.toggleKeys()}
                        if(s.feedback.keys)com.jdjy.feedback.StrengthControl(s.feedback)
                    }
                    MenuAction("调整触控布局"){show("布局")}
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
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        for (n in listOf(1,2,4,8)) MenuTile(n.toString()+"X", s.speed==n) { s.speed=n }
                    }
                    Label("即时存档 · 槽位 " + s.slot,14,accent,true)
                    for (row in (1..com.jdjy.feedback.SLOT_COUNT).chunked(3)) Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        for (n in row) MenuTile("$n · "+if(n in s.slots) "有档" else "空",s.slot==n) { s.slot=n }
                    }
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        MenuTile("保存") { s.request(DsAction.SAVE) }
                        MenuTile("读取") { s.request(DsAction.LOAD) }
                    }
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        MenuTile("导入 .sav") { savePicker.launch(arrayOf("*/*")) }
                        MenuTile("导出 .sav") { exporter.launch(s.game.stem + ".sav") }
                    }
                    MenuAction("静音 · "+if(s.muted) "开" else "关",s.muted) {
                        s.muted = !s.muted; prefs.edit().putBoolean("muted",s.muted).apply()
                    }
                    for(tool in listOf("金手指","按键宏","游戏倒带")) {
                        if(!s.recording || tool!="游戏倒带")MenuAction(tool){tools.tool=tool}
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
