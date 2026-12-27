package com.jdjy.rapidgba

import com.jdjy.theme.*

import android.content.SharedPreferences
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp

internal class CardLayout(private val prefs: SharedPreferences) {
    var single by mutableStateOf(prefs.getBoolean("singleColumn", false))
        private set

    fun toggle() {
        single = !single
        prefs.edit().putBoolean("singleColumn", single).apply()
    }
}

@Composable
internal fun rememberCardLayout(): CardLayout {
    val context = LocalContext.current
    return remember(context) { CardLayout(context.getSharedPreferences("mintShelf", 0)) }
}

@Composable
internal fun LayoutButton(layout: CardLayout) {
    val target = mintText(if (layout.single) "切换为网格" else "切换为单列")
    Box(Modifier.size(44.dp).semantics { contentDescription = target }
        .mintClick(panel, action = layout::toggle), contentAlignment = Alignment.Center) {
        if(!palette.pixel && palette.artPath==null) ThemeIcon(if(layout.single)"grid" else "list",ink,24)
        else if(!com.jdjy.theme.Art(if(layout.single)"screens" else "folder",Modifier.size(27.dp))) Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
            repeat(if (layout.single) 2 else 3) {
                Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                    if (layout.single) {
                        repeat(2) { Spacer(Modifier.size(8.dp).background(ink)) }
                    } else {
                        Spacer(Modifier.size(4.dp).background(ink))
                        Spacer(Modifier.size(12.dp, 4.dp).background(ink))
                    }
                }
            }
        }
    }
}

@Composable
internal fun CardTag(label: String, modifier: Modifier = Modifier) {
    val tint = when (label) {
        "GBA", "经营", "生活", "已下载" -> 0xff81edc0
        "NDS", "角色扮演", "冒险" -> 0xffd9baff
        "PSP", "体育", "竞速" -> 0xff82dcff
        "PS2", "策略", "战棋" -> 0xffadbeff
        "NES", "动作", "格斗" -> 0xffffa591
        "PSX", "平台", "休闲" -> 0xffffdf79
        "SFC", "音乐", "解谜", "推理" -> 0xffffb9da
        "PS3", "射击", "潜行", "生存" -> 0xffffbe73
        else -> 0xffc8e6de
    }
    PixelText(label, 12, deep, modifier.background(if(palette.pixel) Color(tint) else androidx.compose.ui.graphics.lerp(Color(tint),mint,.36f),square).padding(horizontal = 5.dp, vertical = 2.dp), true)
}

@Composable
internal fun GameCardFrame(modifier: Modifier, system: String, single: Boolean,
                           cover: @Composable () -> Unit, info: @Composable ColumnScope.() -> Unit) {
    val art = @Composable {
        Box(Modifier.fillMaxWidth().aspectRatio(1.5f)) {
            cover()
            CoverBadge(Modifier.align(Alignment.BottomEnd).padding(4.dp))
            CardTag(system, Modifier.align(Alignment.BottomStart).padding(5.dp).background(deep).padding(1.dp))
        }
    }
    if (single) {
        Row(Modifier.fillMaxWidth().then(modifier).padding(8.dp), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.widthIn(max = 480.dp).fillMaxWidth(.39f)) { art() }
            Column(Modifier.weight(1f).padding(start = 10.dp), verticalArrangement = Arrangement.spacedBy(4.dp), content = info)
        }
    } else {
        Column(Modifier.fillMaxWidth().then(modifier)) {
            art()
            Column(Modifier.padding(9.dp), verticalArrangement = Arrangement.spacedBy(4.dp), content = info)
        }
    }
}

@androidx.compose.runtime.Composable
internal fun cardMinimum(tv: Boolean = false) = when {
    tv -> 208.dp
    androidx.compose.ui.platform.LocalConfiguration.current.screenWidthDp >= 1080 -> 184.dp
    androidx.compose.ui.platform.LocalConfiguration.current.screenWidthDp >= 600 -> 162.dp
    else -> 144.dp
}
