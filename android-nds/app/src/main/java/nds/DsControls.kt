package com.jdjy.litebox

import android.content.Context
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.Window
import androidx.compose.runtime.*
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.window.DialogWindowProvider

internal class DsControls(ctx: Context) {
    val names = listOf("A","B","Select","Start","右","左","上","下","R","L","X","Y","倍速","快存","快读","菜单","A 连发","B 连发")
    private val defaults = listOf(
        listOf("BUTTON_A","BUTTON_B","BUTTON_SELECT","BUTTON_START","DPAD_RIGHT","DPAD_LEFT","DPAD_UP","DPAD_DOWN",
            "BUTTON_R1","BUTTON_L1","BUTTON_X","BUTTON_Y","BUTTON_R2","","","BUTTON_MODE","",""),
        listOf("Z","X","SHIFT_LEFT","ENTER","DPAD_RIGHT","DPAD_LEFT","DPAD_UP","DPAD_DOWN","W","Q","A","S","3","F5","F6","M","N","I")
    ).map { keys -> keys.map { if(it.isEmpty()) 0 else KeyEvent.keyCodeFromString("KEYCODE_"+it) } }
    private val prefs = ctx.getSharedPreferences("nds-controls",0)
    var profiles by mutableStateOf(defaults.mapIndexed { p, keys -> keys.mapIndexed { i,k -> prefs.getInt("$p.$i",k) } })
    private val held = mutableMapOf<Pair<Int,Int>,Int>()
    private var axes = emptySet<Int>()
    fun clear() { held.clear(); axes=emptySet() }
    fun save(p:Int, keys:List<Int>) {
        val e=prefs.edit()
        keys.forEachIndexed { i,k -> e.putInt("$p.$i",k) }
        e.apply()
        profiles=profiles.toMutableList().also { it[p]=keys }
        clear()
    }
    fun reset(p:Int)=defaults[p]
    fun profile(e: KeyEvent)=if(e.isFromSource(InputDevice.SOURCE_GAMEPAD) ||
        e.device?.supportsSource(InputDevice.SOURCE_JOYSTICK)==true || KeyEvent.isGamepadButton(e.keyCode)) 0 else 1
    fun sticks(e:MotionEvent):Set<Int> = buildSet {
        fun axis(id:Int, neg:Int, pos:Int) {
            val v=e.getAxisValue(id)
            if(v < -.55f) add(neg)
            if(v > .55f) add(pos)
        }
        axis(MotionEvent.AXIS_X,-1,-2)
        axis(MotionEvent.AXIS_Y,-3,-4)
        axis(MotionEvent.AXIS_Z,-5,-6)
        axis(MotionEvent.AXIS_RZ,-7,-8)
        axis(MotionEvent.AXIS_HAT_X,21,22)
        axis(MotionEvent.AXIS_HAT_Y,19,20)
        if(e.getAxisValue(MotionEvent.AXIS_LTRIGGER)>.45f || e.getAxisValue(MotionEvent.AXIS_BRAKE)>.45f) add(KeyEvent.KEYCODE_BUTTON_L2)
        if(e.getAxisValue(MotionEvent.AXIS_RTRIGGER)>.45f || e.getAxisValue(MotionEvent.AXIS_GAS)>.45f) add(KeyEvent.KEYCODE_BUTTON_R2)
    }
    fun label(code:Int) = when {
        code==0 -> "未设置"
        code<0 -> listOf("左摇杆左","左摇杆右","左摇杆上","左摇杆下","右摇杆左","右摇杆右","右摇杆上","右摇杆下")[-code-1]
        else -> KeyEvent.keyCodeToString(code).removePrefix("KEYCODE_").removePrefix("BUTTON_")
    }
    fun motion(s:DsSession, e:MotionEvent) {
        val next=sticks(e)
        for(k in axes-next) input(s,0,k,false,-1)
        for(k in next-axes) input(s,0,k,true,-1)
        axes=next
    }
    fun input(s:DsSession,p:Int,code:Int,down:Boolean,device:Int):Boolean {
        if(code==0)return false
        val keys=profiles[p]
        val i=keys.indexOf(if(code in -4..-1 && code !in keys) listOf(21,22,19,20)[-code-1] else code)
        if(i<0)return false
        val key=device to code
        val first=down && key !in held && i !in held.values
        if(down) held[key]=i else held.remove(key)
        val mask=held.values.fold(0){v,k->v or (1 shl k)}
        s.hardwareInput(mask)
        if(first && !s.busy && s.ready) when(i) {
            13 -> s.request(DsAction.SAVE)
            14 -> s.request(DsAction.LOAD)
            15 -> { clear();s.releaseInput();s.menu="菜单" }
        }
        return true
    }
}

@Composable
internal fun DsMapping(controls:DsControls,back:()->Unit) {
    var profile by remember { mutableIntStateOf(0) }
    var drafts by remember { mutableStateOf(controls.profiles) }
    var pending by remember { mutableIntStateOf(-1) }
    fun bind(code:Int) {
        if(pending<0)return
        val keys=drafts[profile].toMutableList()
        val other=keys.indexOf(code)
        if(other>=0 && code!=0)keys[other]=keys[pending]
        keys[pending]=code
        drafts=drafts.toMutableList().also { it[profile]=keys }
        pending=-1
    }
    val window=(LocalView.current.parent as? DialogWindowProvider)?.window
    DisposableEffect(window) {
        val previous=window?.callback
        if(previous!=null) window.callback=object:Window.Callback by previous {
            override fun dispatchKeyEvent(event:KeyEvent):Boolean {
                if(pending<0 || event.keyCode==KeyEvent.KEYCODE_BACK || (event.isSystem && controls.profile(event)!=0))
                    return previous.dispatchKeyEvent(event)
                if(event.action==KeyEvent.ACTION_DOWN && event.repeatCount==0 && controls.profile(event)==profile)
                    bind(event.keyCode)
                return true
            }
            override fun dispatchGenericMotionEvent(event:MotionEvent):Boolean {
                if(profile==0 && pending>=0 && event.isFromSource(InputDevice.SOURCE_JOYSTICK)){
                    controls.sticks(event).singleOrNull()?.let { bind(it) }
                    return true
                }
                return previous.dispatchGenericMotionEvent(event)
            }
        }
        onDispose { if(previous!=null) window.callback=previous }
    }
    Label(if(pending<0)"选择操作，再按下新键。重复键自动交换。" else "等待按键 · "+controls.names[pending],15,accent,true)
    listOf("手柄","键盘").forEachIndexed { p,t -> MenuAction(t,profile==p){profile=p;pending=-1} }
    controls.names.forEachIndexed { i,name ->
        MenuAction(name+" · "+if(i==pending)"请按键…" else controls.label(drafts[profile][i]),pending==i){ pending=if(i==pending)-1 else i }
    }
    if(pending>=0)MenuAction("清除绑定"){bind(0)}
    MenuAction("恢复默认"){drafts=drafts.toMutableList().also{it[profile]=controls.reset(profile)};pending=-1}
    MenuAction("取消",false){back()}
    MenuAction("保存",true){drafts.forEachIndexed(controls::save);back()}
}
