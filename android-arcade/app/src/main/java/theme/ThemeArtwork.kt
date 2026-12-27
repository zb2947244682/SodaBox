package com.jdjy.theme

import android.graphics.BitmapFactory
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.*
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.*
import androidx.compose.ui.platform.*
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.*
import kotlinx.coroutines.*

internal val LocalArtwork=staticCompositionLocalOf<Map<String,ImageBitmap>> { emptyMap() }

@Composable internal fun artwork(style:ResolvedTheme):Map<String,ImageBitmap> {
    val path=style.artPath ?: return emptyMap()
    val assets=LocalContext.current.assets
    val originals=key(path) {
        produceState<Map<String,ImageBitmap>>(emptyMap(),path) {
            value=withContext(Dispatchers.IO) {
                assets.list(path).orEmpty().filter { it.endsWith(".webp") }.take(150).mapNotNull { file ->
                    assets.open("$path/$file").use { BitmapFactory.decodeStream(it) }
                        ?.let { file.removeSuffix(".webp") to it.asImageBitmap() }
                }.toMap()
            }
        }.value
    }
    return remember(originals,style.artAliases) {
        originals + style.artAliases.mapNotNull { (key,source) -> originals[source]?.let { key to it } }
    }
}

@Composable internal fun Art(role:String,m:Modifier,description:String?=null):Boolean {
    val bitmap=LocalArtwork.current[role] ?: return false
    Image(bitmap,description,m,filterQuality=FilterQuality.Medium)
    return true
}

private val words=mapOf("首页" to "nav_home","发现" to "nav_find","游戏库" to "nav_lib",
    "联机" to "nav_net","我的" to "nav_me","更多" to "nav_more","精选推荐" to "title_picks",
    "全部游戏" to "title_all","汽水游戏厅" to "title_brand","继续游戏" to "title_resume",
    "发现游戏" to "title_find","联机中心" to "title_net","猜你喜欢" to "title_like","热门游戏" to "title_hot")

@Composable internal fun hasWordArt(label:String):Boolean =
    LocalConfiguration.current.locales[0].language=="zh" && LocalArtwork.current.containsKey(words[label] ?: "")

@Composable internal fun WordArt(label:String,height:Int,m:Modifier=Modifier):Boolean {
    val role=words[label] ?: return false
    if(!hasWordArt(label)) return false
    Box(m,contentAlignment=Alignment.CenterStart) { Art(role,Modifier.height(height.dp),label) }
    return true
}

// Preserve the corner ornaments, never paint over the center of the LCD.
internal fun Modifier.trimArt(normal:ImageBitmap,outset:Int=0,large:ImageBitmap?=null)=drawWithCache {
    val image=if(large!=null && size.height>140.dp.toPx()) large else normal
    val pad=outset.dp.roundToPx()
    val w=size.width.toInt()+2*pad
    val h=size.height.toInt()+2*pad
    val corner=minOf(w/4,h/4,if(pad>0) pad else (if(h>110.dp.toPx()) 19 else 11).dp.roundToPx())
    val xs=intArrayOf(0,image.width/4,image.width*3/4,image.width)
    val ys=intArrayOf(0,image.height/4,image.height*3/4,image.height)
    val dx=intArrayOf(-pad,corner-pad,w-corner-pad,w-pad)
    val dy=intArrayOf(-pad,corner-pad,h-corner-pad,h-pad)
    onDrawWithContent {
        drawContent()
        if(corner>0) for(x in 0..2) for(y in 0..2) if(x!=1 || y!=1)
            drawImage(image,IntOffset(xs[x],ys[y]),IntSize(xs[x+1]-xs[x],ys[y+1]-ys[y]),
                IntOffset(dx[x],dy[y]),IntSize(dx[x+1]-dx[x],dy[y+1]-dy[y]))
    }
}

@Composable internal fun ArtControl(text:String,mask:Int,down:Boolean,held:Int=0):Boolean {
    val art=LocalArtwork.current
    if(art.isEmpty()) return false
    val zh=LocalConfiguration.current.locales[0].language=="zh"
    val word=text.substringBefore(" ")
    val role=when {
        mask==240 -> "dpad"
        word=="A" || word=="B" -> (if(mask==1024 || mask==2048)"turbo_" else "")+word.lowercase()
        word.uppercase() in listOf("START","SELECT","L","R") -> "key_"+word.lowercase()
        word=="快存" -> if(zh)"key_save" else "save"
        word=="快读" -> if(zh)"key_load" else "load"
        word=="录制" -> "record"
        word=="停止录制" -> "stop"
        word=="双屏" -> "screens"
        word=="↑" -> "up"
        word=="↓" -> "down"
        word=="←" -> "left"
        word=="→" -> "right"
        word=="菜单" -> "menu"
        word=="滤镜" -> "filter"
        word.contains("旋转") || word.contains("横竖") || word.contains("方向") -> "rotate"
        (word.length>1 && word.endsWith("×")) || word.matches(Regex("[0-9]+X")) -> "speed"
        word=="槽位" -> "gem"
        word in listOf("X","Y","△","□","○","×") -> "gem"
        else -> if(down) "plate_red" else if(mask==0) "plate" else "plate_blue"
    }
    if(role !in art) return false
    val press=down && role!="dpad"
    BoxWithConstraints(Modifier.fillMaxSize().scale(if(press).90f else 1f),contentAlignment=Alignment.Center) {
        val wide=zh && maxWidth>maxHeight*1.8f && role in listOf("menu","record")
        Art(if(wide)"key_"+role else role,Modifier.fillMaxSize().alpha(if(press).76f else 1f))
        if(role=="dpad") {
            androidx.compose.foundation.Canvas(Modifier.size(minOf(maxWidth,maxHeight))) {
                for(i in 0..3) if(held and (16 shl i)!=0) {
                    val pos=listOf(Offset(.83f,.5f),Offset(.17f,.5f),Offset(.5f,.17f),Offset(.5f,.83f))[i]*size.width
                    drawCircle(Color.Cyan.copy(.55f),size.width*.12f,pos)
                }
            }
        } else {
            val label=when(role){
                "speed","plate","plate_red","plate_blue" -> text
                "key_save","key_load","save","load","gem" -> text.substringAfter(" ",if(role=="gem") text else "")
                else -> ""
            }
            if(label.isNotEmpty()) {
                val badge=!role.startsWith("plate") && role!="gem"
                val font=minOf(maxHeight.value*.45f,maxWidth.value*1.2f/label.length,22f)
                BasicText(label,Modifier.align(if(badge) Alignment.BottomEnd else Alignment.Center)
                    .then(if(badge) Modifier.background(Color(0xff231e53),androidx.compose.foundation.shape.CircleShape).padding(horizontal=4.dp) else Modifier),
                    style=TextStyle(color=Color.White,fontWeight=FontWeight.Black,fontSize=with(LocalDensity.current){font.dp.toSp()},
                        shadow=Shadow(Color.Black,Offset(1f,2f),4f)),maxLines=1)
            }
        }
    }
    return true
}

private val actions=listOf(
    "金手指" to "wand", "遮罩" to "eye", "倒带" to "timer", "布局" to "screens",
    "静音" to "sound", "存档" to "save", "按键宏" to "stick", "扫码" to "radio",
    "删除" to "trash", "移除" to "trash", "编辑" to "edit", "改名" to "edit",
    "查看" to "eye", "锁定" to "lock", "确定" to "check", "完成" to "check",
    "取消" to "close", "关闭" to "close", "返回" to "back", "刷新" to "refresh",
    "核心" to "chip", "双屏" to "screens", "手柄" to "pad", "映射" to "pad",
    "皮肤" to "lens", "外观" to "palette", "声音" to "sound", "按键" to "key",
    "分享" to "share", "串流" to "radio", "传输" to "radio", "联机" to "radio",
    "倍速" to "speed", "快进" to "lightning", "暂停" to "pause", "重置" to "reset",
    "复位" to "reset", "保存" to "save", "读取" to "load", "设置" to "settings",
    "录制" to "record", "滤镜" to "filter", "收藏" to "heart", "点赞" to "heart",
    "导入" to "folder", "目录" to "folder", "下载" to "down", "宏" to "stick",
    "打赏" to "coins", "关于" to "badge", "更新" to "gift", "推荐" to "trophy",
    "继续" to "wing", "游戏库" to "cartridge", "扫描" to "eye", "退出" to "car"
)

@Composable internal fun ActionMark(label:String,side:Int=19,default:String=""):Boolean {
    if(LocalArtwork.current.isEmpty()) return false
    val role=actions.firstOrNull { label.contains(it.first) }?.second ?: default
    return Art(role,Modifier.size(side.dp))
}
