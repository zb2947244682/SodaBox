package com.jdjy.controller

import com.jdjy.theme.themeSurface
import com.jdjy.rapidgba.palette
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.ui.draw.clip

import android.hardware.input.InputManager
import android.view.*
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.*
import androidx.compose.ui.platform.*
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.unit.*
import androidx.compose.ui.window.*
import com.jdjy.feedback.*

@Composable internal fun WatchPads(pad: Controller, changed: () -> Unit = {}) {
    val context = LocalContext.current
    val latest by rememberUpdatedState(changed)
    DisposableEffect(pad) {
        val manager = context.getSystemService(InputManager::class.java)
        val listener = object : InputManager.InputDeviceListener {
            override fun onInputDeviceAdded(id: Int) = latest()
            override fun onInputDeviceChanged(id: Int) = latest()
            override fun onInputDeviceRemoved(id: Int) { pad.clear(); latest() }
        }
        manager?.registerInputDeviceListener(listener,null)
        onDispose { manager?.unregisterInputDeviceListener(listener); pad.clear() }
    }
}

internal val ControllerFont = staticCompositionLocalOf<androidx.compose.ui.text.font.FontFamily?> { null }
private val colors @Composable get() = LocalGameColors.current ?: GameColors(true)
@Composable private fun Text(value: String, big: Boolean = false) {
    BasicText(uiText(value),style=TextStyle(fontFamily=ControllerFont.current,color=colors.text,fontSize=if(big) 18.sp else 14.sp,lineHeight=22.sp))
}
@Composable private fun Button(value: String, m: Modifier = Modifier, selected: Boolean=false, click: () -> Unit) {
    var focus by remember { mutableStateOf(false) }
    val shape=RoundedCornerShape(palette.radius.dp)
    Box(m.fillMaxWidth().onFocusChanged { focus=it.isFocused }
        .clip(shape).themeSurface(palette,if(selected) colors.primary else colors.raised)
        .border(if(focus) palette.ring.dp else 1.dp,if(focus) palette.focus else colors.edge,shape)
        .clickable(onClick=click).heightIn(min=43.dp).padding(horizontal=4.dp, vertical=8.dp),contentAlignment=Alignment.Center) {
        BasicText(uiText(value),style=TextStyle(fontFamily=ControllerFont.current,
            color=if(selected) colors.onPrimary else colors.text,fontSize=14.sp,
            textAlign=androidx.compose.ui.text.style.TextAlign.Center))
    }
}

// Measure the tallest translated label first, then give every hit target that same height.
@Composable private fun ButtonRow(content: @Composable RowScope.() -> Unit) {
    Row(Modifier.fillMaxWidth().height(IntrinsicSize.Min),
        horizontalArrangement=Arrangement.spacedBy(5.dp), content=content)
}

private fun devices() = InputDevice.getDeviceIds().toList().mapNotNull { InputDevice.getDevice(it) }
    .filter { !it.isVirtual && it.pad() }.associate { it.identity() to it.name }

@Composable internal fun MappingDialog(pad: Controller, close: () -> Unit, record: (() -> Unit)? = null) {
    var pads by remember { mutableStateOf(devices()) }
    var device by remember { mutableStateOf(pads.keys.firstOrNull() ?: keyboard) }
    var pending by remember { mutableStateOf<String?>(null) }
    var editing by remember { mutableStateOf<Combo?>(null) }
    var tab by remember { mutableIntStateOf(0) }
    var reset by remember { mutableStateOf(false) }
    var conflict by remember { mutableStateOf<Pair<Int,String>?>(null) }
    WatchPads(pad) {
        val next = devices()
        if ((pads.isEmpty() && next.isNotEmpty()) || device!=keyboard && device !in next) {
            device = next.keys.firstOrNull() ?: keyboard
            pending=null
            conflict=null
            reset=false
        }
        pads=next
    }
    val actions = when(tab) {
        0 -> (if (pad.streaming && (!pad.television || pad.allowMenu)) pad.game + "菜单" else pad.game).associateWith { it }
        1 -> shortcuts.filterNot { pad.television && !pad.allowMenu && it=="菜单" }.associateWith {
            if(pad.layout.analog && it.endsWith(" 连发")) pad.game[if(it.startsWith("A")) 0 else 1]+" "+uiText("连发") else it
        }
        2 -> pad.track.items.associate { "macro."+it.uid to it.name }
        else -> pad.combos.associate { it.id to it.name }
    }
    val bindings = remember(device,pad.revision,pad.track.items) { pad.bindings(device) }
    fun title(id:String) = pad.track.items.find { "macro."+it.uid==id }?.name
        ?: pad.combos.find { it.id==id }?.name ?: uiText(id)
    fun capture(code: Int) {
        val target = pending ?: return
        val old = bindings[code]
        pending=null
        if(old != null && old != target) conflict=code to target else pad.bind(device,code,target)
    }
    fun back() {
        when {
            conflict!=null -> conflict=null
            reset -> reset=false
            pending!=null -> pending=null
            editing!=null -> editing=null
            else -> close()
        }
    }
    Dialog(::back,properties=DialogProperties(usePlatformDefaultWidth=false)) {
        val window = (LocalView.current.parent as? DialogWindowProvider)?.window
        val onInput by rememberUpdatedState<(Int)->Unit> { capture(it) }
        DisposableEffect(window,device) {
            val old=window?.callback
            if(old!=null) window.callback=object : Window.Callback by old {
                override fun dispatchKeyEvent(event: KeyEvent): Boolean {
                    if(pending==null || !pad.accepts(event) || reserved(event.keyCode)) return (pad.television && !pad.allowMenu && event.fromController()) || old.dispatchKeyEvent(event)
                    if(event.action==KeyEvent.ACTION_DOWN && event.repeatCount==0 && device==event.profileId())
                        onInput(event.keyCode)
                    return true
                }
                override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
                    if(pending!=null && pad.accepts(event) && event.isFromSource(InputDevice.SOURCE_JOYSTICK)) {
                        if(device==event.device?.identity()) axes(event).singleOrNull()?.let(onInput)
                        return true
                    }
                    return (pad.television && !pad.allowMenu && event.fromController()) || old.dispatchGenericMotionEvent(event)
                }
            }
            onDispose { if(old!=null) window.callback=old }
        }
        Column(Modifier.safeDrawingPadding().imePadding().fillMaxHeight(.96f).widthIn(max=620.dp).fillMaxWidth()
            .padding(10.dp).background(colors.surface).border(2.dp,colors.edge).padding(12.dp),
            verticalArrangement=Arrangement.spacedBy(8.dp)) {
            Row(verticalAlignment=Alignment.CenterVertically) {
                Box(Modifier.weight(1f)) { Text(pad.system.uppercase()+" · "+uiText("手柄映射"),true) }
                Button(if(editing!=null || pending!=null || conflict!=null || reset) "取消" else "完成",Modifier.width(86.dp)) { back() }
            }
            key(tab,device,editing?.id,pending,conflict,reset) {
                Column(Modifier.weight(1f,false).verticalScroll(rememberScrollState()),verticalArrangement=Arrangement.spacedBy(8.dp)) {
                    val edit = editing
                    val waiting = pending
                    val change = conflict
                    when {
                        pad.television && pads.isEmpty() -> Text("电视游戏仅支持手柄，请先连接手柄。")
                        edit!=null -> ComboEditor(pad,edit) { editing=null }
                        waiting!=null -> {
                            Text((pads[device] ?: uiText("键盘"))+" · "+title(waiting),true)
                            Text("请按下要绑定的键，或推动一个摇杆方向。")
                        }
                        change!=null -> {
                            Text(controlLabel(change.first)+" · "+title(bindings.getValue(change.first))+" → "+title(change.second))
                            Button("确认改绑") { pad.bind(device,change.first,change.second); conflict=null }
                        }
                        reset -> Button("确认恢复当前设备默认映射") { pad.reset(device); reset=false }
                        else -> {
                            if(pads.isEmpty()) Text("未检测到手柄，连接后可单独设置。")
                            for((id,label) in if (pad.television) pads else pads + (keyboard to uiText("键盘"))) {
                                val same = pads.filterValues { it==label }
                                val caption = if(same.size>1) "$label · ${same.keys.indexOf(id)+1}" else label
                                Button(caption,selected=id==device) { device=id }
                            }
                            if (pad.streaming) Text("串流映射保存在接收设备，按手柄和平台分别记忆。")
                            else ButtonRow {
                                listOf("游戏键","快捷操作","按键宏","组合键").forEachIndexed { i,t ->
                                    Button(t,Modifier.weight(1f).fillMaxHeight(),tab==i) { tab=i }
                                }
                            }
                            if(tab==2 && record!=null) {
                                Text("宏随游戏保存，可绑定已录制的宏。")
                                Button("录制与管理宏",click=record)
                            }
                            if(tab==3) Button("新建组合键",selected=true) { editing=Combo("",listOf(Step(0,3)),true) }
                            Text("点操作添加按键，点已绑定的按键解除。更改自动保存。")
                            for((id,label) in actions) {
                                val codes=bindings.filterValues { it==id }.keys
                                ButtonRow {
                                    Button("＋ "+uiText(label),Modifier.weight(1f).fillMaxHeight()) { pending=id }
                                    if(codes.size==1) Button("− "+controlLabel(codes.first()),Modifier.weight(1f).fillMaxHeight(),true) {
                                        pad.bind(device,codes.first(),null)
                                    }
                                    if(tab==3) Button("编辑",Modifier.width(72.dp).fillMaxHeight()) { editing=pad.combos.first { it.id==id } }
                                }
                                if(codes.size>1) for(pair in codes.chunked(2)) ButtonRow {
                                    for(code in pair) Button("− "+controlLabel(code),Modifier.weight(1f).fillMaxHeight(),true) {
                                        pad.bind(device,code,null)
                                    }
                                }
                            }
                            Button("恢复默认") { reset=true }
                        }
                    }
                }
            }
        }
    }
}

@Composable private fun ComboEditor(pad: Controller, initial: Combo, close: ()->Unit) {
    var name by remember { mutableStateOf(initial.name) }
    var steps by remember { mutableStateOf(initial.steps) }
    var hold by remember { mutableStateOf(initial.hold) }
    var index by remember { mutableIntStateOf(0) }
    var removing by remember { mutableStateOf(false) }
    val selected = steps[index]
    fun update(step: Step) { steps=steps.toMutableList().also { it[index]=step } }
    Text("同一步内同时按下，步骤依次执行。空步骤表示松开等待。")
    BasicTextField(name,{ name=it.take(24) },Modifier.fillMaxWidth().background(colors.canvas).padding(12.dp),
        singleLine=true,textStyle=TextStyle(fontFamily=ControllerFont.current,color=colors.text,fontSize=16.sp),cursorBrush=SolidColor(colors.accent),
        decorationBox={ input -> Box { if(name.isEmpty()) Text("组合键名称"); input() } })
    ButtonRow {
        Button("单次执行",Modifier.weight(1f).fillMaxHeight(),!hold){ hold=false }
        Button("按住最后一步",Modifier.weight(1f).fillMaxHeight(),hold){ hold=true }
    }
    for((i,step) in steps.withIndex()) {
        val keys=pad.game.filterIndexed { j,_ -> step.mask and pad.layout.bit(j)!=0 }.joinToString(" + ") { uiText(it) }.ifEmpty { uiText("等待") }
        val duration=if(hold && i==steps.lastIndex) uiText("按住") else step.frames.toString()+" "+uiText("帧")
        Button("${i+1}.  $keys  ·  $duration",selected=i==index){ index=i }
    }
    for(group in pad.game.indices.chunked(4)) ButtonRow {
        for(i in group) {
            val bit=pad.layout.bit(i)
            Button(pad.game[i],Modifier.weight(1f).fillMaxHeight(),selected.mask and bit!=0) { update(selected.copy(mask=selected.mask xor bit)) }
        }
    }
    if(!hold || index!=steps.lastIndex) ButtonRow {
        for(delta in listOf(-10,-1,1,10)) Button(if(delta>0) "+$delta" else "$delta",Modifier.weight(1f).fillMaxHeight()) {
            update(selected.copy(frames=(selected.frames+delta).coerceIn(1,600)))
        }
    }
    ButtonRow {
        if(steps.size<60) Button("插入下一步",Modifier.weight(1f).fillMaxHeight()) {
            steps=steps.toMutableList().also { it.add(index+1,Step(0,3)) }; index++
        }
        if(steps.size>1) Button("删除此步",Modifier.weight(1f).fillMaxHeight()) {
            steps=steps.toMutableList().also { it.removeAt(index) }; index=minOf(index,steps.lastIndex)
        }
    }
    val others=pad.combos.filterNot { it.id==initial.id }
    when {
        name.isBlank() || others.any { it.name==name.trim() } -> Text("请输入不重复的名称")
        steps.none { it.mask!=0 } || hold && steps.last().mask==0 -> Text("请选择按键，按住模式的最后一步不能为空")
        else -> Button("保存组合键",selected=true) {
            val result = initial.copy(name=name.trim(),steps=steps,hold=hold)
            pad.store(if(initial in pad.combos) pad.combos.map { if(it.id==initial.id) result else it } else others+result)
            close()
        }
    }
    if(initial in pad.combos) Button(if(removing) "确认删除并解除绑定" else "删除组合键") {
        if(removing) { pad.store(others); close() } else removing=true
    }
}
