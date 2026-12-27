package com.jdjy.feedback

import android.graphics.Bitmap
import com.jdjy.theme.themeSurface
import com.jdjy.rapidgba.LayoutGrid
import com.jdjy.rapidgba.gridAxis
import com.jdjy.rapidgba.gridStep
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.*
import androidx.compose.foundation.*
import androidx.compose.foundation.gestures.detectDragGesturesAfterLongPress
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.*
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.*
import kotlinx.coroutines.*
import kotlin.math.roundToInt

private val gold @Composable get() = LocalGameColors.current?.highlight ?: Color(0xffffdf94)
private val white @Composable get() = LocalGameColors.current?.text ?: Color(0xfff1f5ff)
private val dim @Composable get() = LocalGameColors.current?.muted ?: Color(0xffb8bad7)
private val rounded @Composable get() = com.jdjy.rapidgba.square

@Composable private fun T(s: String, color: Color = white, big: Boolean = false, m: Modifier = Modifier, literal: Boolean = false) {
    BasicText(if (literal) s else uiText(s), m, style = TextStyle(fontFamily=com.jdjy.rapidgba.mintFont,color=color, fontSize=if(big) 17.sp else 14.sp,
        fontWeight=if(big) FontWeight.Bold else FontWeight.Normal, lineHeight=21.sp))
}

@Composable private fun Button(s: String, active: Boolean = false, m: Modifier = Modifier.gameAction(), click: () -> Unit) {
    val shades = LocalGameColors.current?.let { if (active) it.action else it.button } ?: if (active) listOf(Color(0xffffebb5), Color(0xffffbf6e)) else listOf(Color(0xff49437f), Color(0xff2c2951))
    Box(m.fillMaxWidth().clip(rounded).themeSurface(com.jdjy.rapidgba.palette,shades.first())
        .clickable(role=androidx.compose.ui.semantics.Role.Button, onClick=click)
        .heightIn(min=46.dp).padding(6.dp), contentAlignment=Alignment.Center) {
        T(s, if(active) LocalGameColors.current?.onPrimary ?: Color(0xff211931) else white)
    }
}

@Composable private fun Field(value: String, hint: String, multi: Boolean = false, update: (String) -> Unit) {
    BasicTextField(value, update, Modifier.fillMaxWidth().background(LocalGameColors.current?.canvas ?: Color(0xff11112a),rounded)
        .border(1.dp, Color(0xff55527e),rounded).padding(12.dp),
        keyboardOptions=if (multi) androidx.compose.foundation.text.KeyboardOptions(keyboardType=androidx.compose.ui.text.input.KeyboardType.Ascii)
            else androidx.compose.foundation.text.KeyboardOptions.Default,
        singleLine=!multi, minLines=if(multi) 4 else 1, maxLines=if(multi) 8 else 1,
        textStyle=TextStyle(color=white,fontSize=16.sp), cursorBrush=SolidColor(gold),
        decorationBox = { input -> Box { if(value.isEmpty()) T(hint,dim); input() } })
}

@Composable private fun Choices(labels: List<String>, selected: Int, choose: (Int) -> Unit) {
    Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.spacedBy(6.dp)) {
        labels.forEachIndexed { i, s -> Button(s,i==selected,Modifier.weight(1f)) { choose(i) } }
    }
}

@Composable internal fun GbaToolPanel(tools: GbaTools, title: String, play: () -> Unit,
    restore: (Long, ByteArray) -> Boolean, dump: (Long) -> ByteArray?) {
    val scope = rememberCoroutineScope()
    var busy by remember { mutableStateOf(false) }
    fun runTask(job: suspend () -> Unit) {
        if (busy) return
        busy = true
        tools.notice = ""
        scope.launch {
            try { job() }
            catch (_: TimeoutCancellationException) { tools.notice = "操作超时，请重试" }
            catch (e: CancellationException) { throw e }
            catch (e: Exception) { tools.notice = if (e is IllegalArgumentException || e is IllegalStateException)
                e.message ?: "操作失败" else "操作失败，请检查文件和权限" }
            finally { busy = false }
        }
    }
    val track = tools.macros.track
    fun close() { if (!busy) { tools.notice=""; tools.tool="" } }
    Column(Modifier.fillMaxWidth(),verticalArrangement=Arrangement.spacedBy(10.dp)) {
        Row(verticalAlignment=Alignment.CenterVertically) {
            T(tools.tool, gold, true, Modifier.weight(1f))
            T("返回菜单",white,m=Modifier.clickable { close() }.padding(12.dp))
        }
        if (tools.tool == "金手指") Choices(listOf("我的代码", "搜索数值"), if(tools.searching) 1 else 0) {
            if (!busy) { tools.searching=it==1; tools.notice="" }
        }
        if (busy || tools.notice.isNotBlank()) T(if (busy) "处理中…" else tools.notice,gold)
        key(tools.tool, tools.searching) {
            Column(Modifier.weight(1f,false).verticalScroll(rememberScrollState()),
                verticalArrangement=Arrangement.spacedBy(10.dp)) {
                when (tools.tool) {
                    "金手指" -> if (tools.searching) SearchPanel(tools, ::runTask, play)
                                else CodePanel(tools, title, ::runTask)
                    "按键宏" -> MacroPanel(tools.macros, play)
                    "游戏倒带" -> Timeline(tools) { point ->
                        runTask {
                            val bytes = withContext(Dispatchers.Default) { point.unpack() }
                            tools.request { h ->
                                val backup = requireNotNull(dump(h))
                                if (!restore(h, bytes)) {
                                    restore(h, backup)
                                    error("恢复失败，已尝试还原")
                                }
                                tools.history.branch(point)
                                tools.matches = null
                                tools.restored = true
                            }
                            play()
                        }
                    }
                }
            }
        }
        if (!busy && (tools.tool != "游戏倒带" || tools.history.list().isEmpty()) && track.draft == null)
            Button("继续游戏",true) { play() }
    }
}

private typealias Task = (suspend () -> Unit) -> Unit

@Composable private fun CodePanel(tools: GbaTools, title: String, run: Task) {
    val cr = LocalContext.current.contentResolver
    val items = tools.codes
    var editing by remember { mutableIntStateOf(-1) }
    var deleting by remember { mutableStateOf(false) }
    var name by remember { mutableStateOf("") }
    var lines by remember { mutableStateOf("") }
    val load = rememberLauncherForActivityResult(OpenDocument()) { uri ->
        if (uri != null) run {
            val added = withContext(Dispatchers.IO) {
                val bytes = requireNotNull(cr.openInputStream(uri)).use { input ->
                    val buffer = ByteArray(CodeFile.LIMIT + 1)
                    var count = 0
                    while (count < buffer.size) {
                        val n = input.read(buffer, count, buffer.size - count)
                        if (n <= 0) break
                        count += n
                    }
                    buffer.copyOf(count)
                }
                require(bytes.size <= CodeFile.LIMIT) { "文件超过 128 KiB" }
                CodeFile.decode(bytes.decodeToString(throwOnInvalidSequence=true),true)
            }
            val merged = (items + added).distinctBy { it.lines }
            tools.change(merged)
            tools.notice = "新增 ${merged.size-items.size} 项，跳过重复 ${items.size+added.size-merged.size} 项"
        }
    }
    val export = rememberLauncherForActivityResult(CreateDocument("text/plain")) { uri ->
        if (uri != null) run {
            withContext(Dispatchers.IO) {
                requireNotNull(cr.openOutputStream(uri,"wt")).use { it.write(CodeFile.encode(items).toByteArray()) }
            }
            tools.notice = "已导出 ${items.size} 项"
        }
    }
    if (editing >= 0) {
        val old = items.getOrNull(editing)
        Field(name,"名称，例如 金币") { name=it.take(60) }
        Field(lines,"每行一条代码，可粘贴多行",true) { lines=it.take(CodeFile.LIMIT+1) }
        T(if(tools.nds) "支持主内存地址:数值及 Action Replay 0、1、2 型直接写入。新增后手动开启。" else "支持 8 位地址:数值、CodeBreaker 和核心可识别的 GameShark / Action Replay 代码。新增后手动开启。",dim)
        GameGrid {
            Button("保存",true) {
                run {
                    val entry = CodeFile.code(name, lines, old?.on == true)
                    tools.change(items.toMutableList().apply { if (old == null) add(entry) else set(editing,entry) })
                    editing=-1
                }
            }
            Button("取消") { editing=-1; tools.notice="" }
        }
        if (old != null) Button(if (deleting) "确认删除「${old.name}」" else "删除此项") {
            if (!deleting) deleting=true
            else run { tools.change(items.filterIndexed { i,_ -> i!=editing }); editing=-1 }
        }
        return
    }
    fun edit(i: Int) {
        editing=i; deleting=false
        name=items.getOrNull(i)?.name.orEmpty()
        lines=items.getOrNull(i)?.lines.orEmpty()
        tools.notice=""
    }
    T("已启用 ${items.count { it.on }} / ${items.size}   ·   仅对本游戏生效",dim)
    GameGrid {
        Button("添加代码",true) { edit(items.size) }
        Button("导入文件") { load.launch(arrayOf("*/*")) }
        if (items.isNotEmpty()) {
            Button("导出全部") { export.launch("$title.cheats") }
            Button("全部关闭") { run { tools.change(items.map { it.copy(on=false) }) } }
        }
    }
    T("导入 UTF-8 文本，使用 # 名称 分组。点名称编辑。关闭代码不会撤销已写入的数值，建议先手动存档。",dim)
    items.forEachIndexed { i, item ->
        Row(Modifier.fillMaxWidth().background(Color(0x443f4072),rounded),
            verticalAlignment=Alignment.CenterVertically) {
            Column(Modifier.weight(1f).clickable { edit(i) }.padding(10.dp)) {
                T(item.name,if(item.on) gold else white,true,literal=true)
                T(item.lines.substringBefore('\n') + if ('\n' in item.lines) " …" else "",dim)
            }
            Box(Modifier.width(86.dp).padding(6.dp)) {
                Button(if (item.on) "已开启" else "关闭",item.on) {
                    run { tools.change(items.toMutableList().apply { set(i,item.copy(on=!item.on)) }) }
                }
            }
        }
    }
}

@Composable private fun SearchPanel(tools: GbaTools, run: Task, play: () -> Unit) {
    val result = tools.matches
    val width = tools.width
    var selected by remember(result) { mutableIntStateOf(-1) }
    var page by remember(result) { mutableIntStateOf(0) }
    var number by remember { mutableStateOf("") }
    var label by remember { mutableStateOf("") }
    if (selected >= 0 && result != null) {
        val address = tools.address(selected)
        val tag = hex(address.toLong(),8)
        T("$tag   ·   ${width*8} 位   ·   上次搜索值 ${result.value(selected)}",gold)
        Field(number,"新数值") { number=it.take(12) }
        Field(label,"锁定名称（可选）") { label=it.take(60) }
        T("修改一次会立即写入。锁定会新增并开启一条金手指，可在「我的代码」关闭。",dim)
        GameGrid {
            Button("修改一次",true) {
                run {
                    val value = inputValue(number,width)
                    val bytes = tools.request { h ->
                        check(GbaNative.write(h,address,width,value)) { "地址无效，请重新搜索" }
                        tools.modified=true
                        requireNotNull(GbaNative.ram(h))
                    }
                    tools.matches=result.copy(bytes=bytes)
                    tools.notice="已修改为 $value"
                }
            }
            Button("保存并锁定") {
                run {
                    val value=inputValue(number,width)
                    val entry=CodeFile.code(label.ifBlank { "锁定 $tag" },tag+":"+hex(value,width*2),true)
                    tools.change(tools.codes+entry)
                    tools.searching=false
                    tools.notice="已锁定，继续游戏后生效"
                }
            }
        }
        Button("返回结果") { selected=-1 }
        return
    }
    if (result == null) {
        T("先搜索游戏中看到的数值，再继续游戏让它变化，回来用新数值缩小范围。修改前请手动存档。",dim)
        Choices(listOf("8 位","16 位","32 位"),listOf(1,2,4).indexOf(width)) {
            tools.width=1 shl it
        }
    } else T("找到 ${result.offsets.size} 个地址   ·   ${width*8} 位无符号整数",gold,true)
    Field(tools.query,"十进制数值或 0x 开头的十六进制") { tools.query=it.take(12) }
    fun scan(match: Match) {
        run {
            val value = if (match == Match.EXACT) inputValue(tools.query,width) else 0L
            val bytes = tools.request { requireNotNull(GbaNative.ram(it)) }
            tools.matches = withContext(Dispatchers.Default) { searchRam(result,bytes,width,match,value) }
        }
    }
    GameGrid {
        Button(if (result==null) "首次搜索" else "按新值筛选",true) { scan(Match.EXACT) }
        if (result==null) Button("未知初值") { scan(Match.ANY) }
        else {
            Button("重新搜索") { tools.matches=null; tools.query=""; tools.notice="" }
            listOf(Match.UP,Match.DOWN,Match.DIFFERENT,Match.SAME).forEach { mode ->
                Button(mode.title) { scan(mode) }
            }
        }
    }
    if (result != null) {
        val count = result.offsets.size
        if (count == 0) T("没有匹配项，请重新搜索或更换位宽。",dim)
        else {
            T("点地址修改。数值来自最近一次搜索，回到游戏可继续筛选。",dim)
            if (count > 10) Choices(listOf("上一页","${page+1} / ${(count+9)/10}","下一页"),-1) {
                page=(page+it-1).coerceIn(0,(count-1)/10)
            }
            for (i in page*10 until minOf(count,(page+1)*10)) {
                val at=result.offsets[i]
                Button(hex(tools.address(at).toLong(),8)+"    ·    "+result.value(at)+"    ›") {
                    selected=at; number=result.value(at).toString(); label=""
                }
            }
        }
    }
}

@Composable private fun Timeline(tools: GbaTools, restore: (RewindPoint) -> Unit) {
    val history=tools.history
    val points=remember(tools.rewind) { history.list() }
    var index by remember(points) { mutableIntStateOf(points.lastIndex) }
    T("开启后每约半秒记录一次画面与状态，最多保留最近两分钟。关闭或退出游戏会清空。",dim)
    var confirmClear by remember { mutableStateOf(false) }
    if (confirmClear) GameGrid {
        Button("确认关闭并清空") { tools.setHistory(false); confirmClear=false }
        Button("取消") { confirmClear=false }
    } else Button(if (tools.rewind) "已开启 · 关闭并清空" else "开启倒带记录",!tools.rewind) {
        if (tools.rewind && points.isNotEmpty()) confirmClear=true else tools.setHistory(!tools.rewind)
    }
    if (!tools.rewind || points.isEmpty()) {
        if (tools.rewind) T("请继续游戏几秒后再回来查看。",gold)
        return
    }
    val point=points[index]
    val image=remember(point) { Bitmap.createBitmap(point.picture,if(tools.nds)128 else 120,if(tools.nds)192 else 80,Bitmap.Config.ARGB_8888).asImageBitmap() }
    Box(Modifier.fillMaxWidth(),contentAlignment=Alignment.Center) {
        Image(image,"倒带画面",Modifier.widthIn(max=236.dp).fillMaxWidth().aspectRatio(if(tools.nds)2f/3 else 1.5f))
    }
    T("约 ${(history.frame-point.frame)*10/60/10.0} 秒前   ·   ${index+1} / ${points.size}",gold,true)
    fun seek(x: Float, size: Int) {
        index=(x/size*points.lastIndex).roundToInt().coerceIn(points.indices)
    }
    val track = dim
    val thumbColor = gold
    Canvas(Modifier.fillMaxWidth().height(44.dp)
        .pointerInput(points) { detectTapGestures { seek(it.x,size.width) } }
        .pointerInput(points) { detectDragGestures { event,_ -> seek(event.position.x,size.width) } }) {
        val end=Offset(size.width,center.y)
        val thumb=Offset(if (points.size==1) size.width else size.width*index/points.lastIndex,center.y)
        drawLine(track.copy(alpha=.35f),Offset(0f,center.y),end,5.dp.toPx())
        drawLine(thumbColor,Offset(0f,center.y),thumb,5.dp.toPx())
        drawCircle(thumbColor,9.dp.toPx(),thumb)
    }
    GameGrid {
        Button("早一点") { index=maxOf(0,index-1) }
        Button("晚一点") { index=minOf(points.lastIndex,index+1) }
    }
    T("恢复后会丢弃该时刻之后的倒带记录，游戏内已写入的存档文件不会回退。",dim)
    Button("恢复此刻并继续",true) { restore(point) }
}

@Composable internal fun MacroPanel(macros: Macros, play: () -> Unit) {
    val track=macros.track
    val items=track.items
    val draft=track.draft
    var index by remember { mutableIntStateOf(-1) }
    var name by remember { mutableStateOf("") }
    var loop by remember { mutableStateOf(false) }
    var visible by remember { mutableStateOf(true) }
    var deleting by remember { mutableStateOf(false) }
    val entry=items.getOrNull(index)
    val frames=draft ?: entry?.keys
    if (frames != null) {
        if (frames.isEmpty()) {
            T("没有录到按键。开始录制后请先操作游戏按键，再停止录制。",dim)
            Button("重新录制") { track.capture(); play() }
            Button("取消") { track.draft=null }
            return
        }
        T("录制时长约 ${frames.size*10/60/10.0} 秒   ·   ${frames.size} 帧",gold)
        Field(name,"按钮名称，最多 8 字") { name=it.take(8) }
        Choices(listOf("单次播放","循环播放"),if(loop) 1 else 0) { loop=it==1 }
        Choices(listOf("仅菜单使用","显示屏幕按钮"),if(visible) 1 else 0) { visible=it==1 }
        GameGrid {
            Button("保存",true) {
                val old=entry ?: KeyMacro("",frames,x=.15f+(items.size%3)*.35f,y=.34f+(items.size/3)*.09f,
                    wideX=.16f+(items.size%4)*.22f,wideY=.1f+(items.size/4)*.2f)
                val macro=old.copy(name=name.ifBlank { "宏 ${if(index<0) items.size+1 else index+1}" },loop=loop,visible=visible)
                macros.save(items.toMutableList().apply { if(entry==null) add(macro) else set(index,macro) })
                track.draft=null; index=-1
            }
            Button("取消") { track.draft=null; index=-1 }
        }
        if (entry != null) Button(if(deleting) "确认删除此宏" else "删除") {
            if (!deleting) deleting=true
            else { macros.save(items.filterIndexed { i,_ -> i!=index }); index=-1 }
        }
        return
    }
    T("最多录制 30 秒，保留组合键、长按和间隔。竖屏横滑查看更多，横屏长按拖动。再点一次停止循环。录制和播放建议使用相同倍速。",dim)
    if(items.size < 12) Button("录制新宏",true) { track.capture(); play() }
    items.forEachIndexed { i, macro ->
        T(macro.name+"   ·   "+(if(macro.loop) "循环" else "单次")+(if(macro.visible) "   ·   屏幕按钮" else ""),gold)
        GameGrid {
            Button("播放") { track.trigger(i); play() }
            Button("编辑") { index=i; name=macro.name; loop=macro.loop; visible=macro.visible; deleting=false }
        }
    }
}

@Composable private fun PortraitMacros(track: MacroTrack, dock: MacroDock, stop: () -> Unit) {
    val density = androidx.compose.ui.platform.LocalDensity.current
    val scroll = rememberScrollState()
    val items = track.items.indices.filter { track.items[it].visible || track.playing == it }
    val recording = track.capturing
    val buttonWidth = if (recording) 160.dp else 88.dp
    val gap = 8.dp
    val selected = items.indexOf(track.playing)
    LaunchedEffect(selected, recording, scroll.maxValue) {
        if (selected >= 0 && !recording && scroll.viewportSize > 0) {
            val start = with(density) { (buttonWidth + gap).roundToPx() } * selected
            val end = start + with(density) { buttonWidth.roundToPx() }
            if (start < scroll.value || end > scroll.value + scroll.viewportSize) scroll.scrollTo(start)
        }
    }
    Row(Modifier.fillMaxWidth().offset { IntOffset(0, dock.top) }
        .height(with(density) { dock.height.toDp() })
        .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal))
        .padding(horizontal = 12.dp).horizontalScroll(scroll),
        horizontalArrangement = Arrangement.spacedBy(gap, Alignment.CenterHorizontally),
        verticalAlignment = Alignment.CenterVertically) {
        for (i in if (recording) listOf(-1) else items) {
            val active = recording || track.playing == i
            val caption = when {
                recording -> uiText("停止录制")
                active -> uiText("停止")
                else -> track.items[i].name
            }
            Box(Modifier.width(buttonWidth).fillMaxHeight().clip(rounded)
                .background(if (active) LocalGameColors.current?.primary ?: gold else Color(0xd32b3454))
                .clickable {
                    if (recording) { track.stop(); stop() } else track.trigger(i)
                }.padding(horizontal = 6.dp), contentAlignment = Alignment.Center) {
                BasicText(caption, maxLines = 1, overflow = TextOverflow.Ellipsis,
                    style = TextStyle(color = if (active) LocalGameColors.current?.onPrimary ?: Color.Black else Color.White, fontSize = 14.sp))
            }
        }
    }
}

@Composable internal fun MacroOverlay(macros: Macros, dock: MacroDock?, snap: Boolean = false, stop: () -> Unit) {
    val track=macros.track
    if (dock != null) {
        Box(Modifier.fillMaxSize()) { PortraitMacros(track, dock, stop) }
        return
    }
    BoxWithConstraints(Modifier.fillMaxSize().safeDrawingPadding().padding(6.dp)) {
        if (track.capturing) {
            Button("停止录制",true,Modifier.align(Alignment.TopCenter).width(112.dp)) { track.stop(); stop() }
            return@BoxWithConstraints
        }
        val maxX=(constraints.maxWidth-with(androidx.compose.ui.platform.LocalDensity.current) { 82.dp.roundToPx() }).coerceAtLeast(1)
        val maxY=(constraints.maxHeight-with(androidx.compose.ui.platform.LocalDensity.current) { 46.dp.roundToPx() }).coerceAtLeast(1)
        val step = gridStep(snap)
        var dragging by remember { mutableStateOf(false) }
        if (dragging) LayoutGrid(step)
        track.items.forEachIndexed { i, macro ->
            if (!macro.visible && track.playing != i) return@forEachIndexed
            key(i,macro) {
                var x by remember { mutableFloatStateOf(macro.wideX) }
                var y by remember { mutableFloatStateOf(macro.wideY) }
                val active=track.playing==i
                Box(Modifier.offset { IntOffset((maxX*x).roundToInt(),(maxY*y).roundToInt()) }
                    .size(82.dp,46.dp).clip(rounded).background(if(active) LocalGameColors.current?.primary ?: gold else Color(0xb3302c58))
                    .pointerInput(maxX,maxY,step) {
                        var raw = Offset.Zero
                        detectDragGesturesAfterLongPress(onDragStart = {
                            raw = Offset(x * maxX, y * maxY)
                            dragging = true
                        }, onDragCancel = { dragging = false }, onDragEnd={
                            dragging = false
                            val moved=macro.copy(wideX=x,wideY=y)
                            macros.save(track.items.toMutableList().apply { set(i,moved) })
                        }) { change,delta ->
                            change.consume()
                            raw = Offset((raw.x + delta.x).coerceIn(0f,maxX.toFloat()),
                                (raw.y + delta.y).coerceIn(0f,maxY.toFloat()))
                            x = gridAxis(raw.x, maxX/2f, step, 0f, maxX.toFloat()) / maxX
                            y = gridAxis(raw.y, maxY/2f, step, 0f, maxY.toFloat()) / maxY
                        }
                    }.clickable { track.trigger(i) }.padding(4.dp),contentAlignment=Alignment.Center) {
                    BasicText(if(active) uiText("停止") else macro.name,maxLines=1,overflow=TextOverflow.Ellipsis,
                        style=TextStyle(color=if(active) LocalGameColors.current?.onPrimary ?: Color.Black else Color.White,fontSize=14.sp))
                }
            }
        }
    }
}
