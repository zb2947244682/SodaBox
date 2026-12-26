package com.jdjy.rapidgba

import android.content.Context
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.OpenDocument
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.*
import com.jdjy.overlay.*
import kotlinx.coroutines.launch

internal val Mask.title get()=when(this) {
    Mask.OFF -> "关闭遮罩"
    Mask.LCD -> "LCD 网格"
    Mask.LINES -> "扫描线"
    Mask.CRT -> "CRT 暗角"
    Mask.BEZEL -> "薄荷边框"
    Mask.CUSTOM -> "自定义遮罩"
}

internal val extraKeys = listOf("A连发","B连发","菜单","横竖屏","倍速","滤镜","快存","快读","切换槽位","录制","按键宏")
internal class DeckOptions(context:Context,val overlay:OverlayProfile) {
    private val prefs=context.getSharedPreferences("deckOptions",0)
    private val library=context.getSharedPreferences("library",0)
    var hideAll by mutableStateOf(library.getBoolean("hideGameKeys",false))
        private set
    fun toggleAll() {
        hideAll=!hideAll
        library.edit().putBoolean("hideGameKeys",hideAll).apply()
    }
    var hidden by mutableStateOf(prefs.getStringSet("hidden",emptySet()).orEmpty().toSet())
        private set
    var opened by mutableStateOf(false)
    var masks by mutableStateOf(true)
    fun show(screen:Boolean) { masks=screen; opened=true }
    fun hide(names:Set<String>) {
        if(hideAll) toggleAll()
        hidden=names
        prefs.edit().putStringSet("hidden",names).apply()
    }
}
internal val LocalDeckOptions = staticCompositionLocalOf<DeckOptions> { error("ConsoleTheme required") }

@Composable
internal fun DeckOptionsDialog(options:DeckOptions) {
    val profile=options.overlay
    val scope=rememberCoroutineScope()
    val picker=rememberLauncherForActivityResult(OpenDocument()) { uri ->
        if(uri!=null) scope.launch { profile.install(uri) }
    }
    if(!options.opened) return
    ConsoleDialog({options.opened=false}) {
        ConsolePanel {
            Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                MenuTile("全局遮罩",options.masks){ options.masks=true }
                MenuTile("辅助按键",!options.masks){ options.masks=false }
                MenuTile("完成"){ options.opened=false }
            }
            if(options.masks) {
                BoxWithConstraints(Modifier.fillMaxWidth().height(108.dp).plate()) {
                    MintArt(0,Modifier.fillMaxSize())
                    val bounds=IntRect(0,0,constraints.maxWidth,constraints.maxHeight)
                    ScreenOverlay(profile,listOf(bounds))
                }
                ActionList {
                    Mask.entries.forEach { mode ->
                        if(mode!=Mask.CUSTOM || profile.installed)
                            MenuAction(mode.title,profile.mode==mode){ profile.change(mode) }
                    }
                }
                Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(10.dp)){
                    ConsoleAction("−"){profile.change(alpha=profile.opacity-5)}
                    Label("不透明度 · "+profile.opacity+"%",15,ink,true,Modifier.weight(1f))
                    ConsoleAction("＋"){profile.change(alpha=profile.opacity+5)}
                }
                if(profile.mode==Mask.CUSTOM) {
                    MenuAction(if(profile.full)"强制全屏" else "按配置显示",profile.full){
                        profile.change(screen=!profile.full)
                    }
                }
                Label("支持透明 PNG，或含 CFG 和 PNG 的 RetroArch ZIP。只读取静态图层，按键由本机控制。",13,sub)
                if(profile.failed) Label("无法读取遮罩。请选择有效 PNG 或 ZIP，文件不超过 24 MiB。",14,palette.danger)
                if(profile.busy) Label("正在读取遮罩…")
                else Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                    MenuTile(if(profile.installed)"替换遮罩" else "导入遮罩",true){ picker.launch(arrayOf("*/*")) }
                    if(profile.installed) MenuTile("移除遮罩"){ profile.remove() }
                }
            } else {
                Label("横竖屏共用。隐藏菜单后，用系统返回键或返回手势打开暂停菜单。",14,sub)
                Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                    MenuTile("全部显示",!options.hideAll && options.hidden.isEmpty()){options.hide(emptySet())}
                    MenuTile("只留原机按键",options.hidden.containsAll(extraKeys)){options.hide(extraKeys.toSet())}
                }
                ActionList {
                    extraKeys.forEach { key ->
                        val visible=!options.hideAll && key !in options.hidden
                        val label=if(key=="录制") "录制与分享" else key
                        MenuAction((if(visible)"− " else "＋ ")+mintText(label),visible) {
                            options.hide(if(visible) options.hidden+key else options.hidden-key)
                        }
                    }
                }
                Label("高亮的按键已显示。点击可单独添加或隐藏，已有位置会保留。",13,sub)
            }
        }
    }
}
