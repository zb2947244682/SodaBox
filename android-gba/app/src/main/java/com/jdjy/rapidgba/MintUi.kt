package com.jdjy.rapidgba

import androidx.compose.foundation.*
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsFocusedAsState
import androidx.compose.foundation.interaction.PressInteraction
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.filter
import kotlinx.coroutines.delay
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.semantics.*
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.*
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.*
import com.jdjy.feedback.uiText

internal val mintFont = FontFamily(Font(R.font.mint_pixel))
internal val mint @Composable get() = palette.skin.key
internal val butter = Color(0xffffce56)
internal val deep = Color(0xff18393a)
internal val square = RoundedCornerShape(4.dp)

internal enum class ArcadeSkin(val title:String,val key:Color,val base:Color,val shell:Color,
    val night:Color,val focus:Color,val face:Color=butter,val turbo:Color=Color(0xffff746a)) {
    MINT("薄荷牧场",Color(0xff6ce6b5),Color(0xffecf5db),Color(0xff9ee9bf),Color(0xff235552),Color(0xff11604a)),
    BERRY("莓果汽水",Color(0xffffabc5),Color(0xffffe8ee),Color(0xffffb8cc),Color(0xff663951),Color(0xff902551)),
    OCEAN("海盐蓝",Color(0xff80d9ff),Color(0xffe1f4ff),Color(0xff91d5f2),Color(0xff24466f),Color(0xff165583)),
}

internal class MintPalette(val dark:Boolean,val skin:ArcadeSkin=ArcadeSkin.MINT) {
    val shell=if(dark) skin.night else skin.shell
    private val classic=skin==ArcadeSkin.MINT
    private fun tone(color:Color)=if(classic) color else lerp(color,if(dark) skin.night else skin.base,.43f)
    private val mint=skin.key
    val canvas = if(dark) tone(Color(0xff182734)) else skin.base
    val surface = tone(if(dark) Color(0xff263645) else Color(0xfffffef1))
    val raised = if(classic) { if(dark) Color(0xff374b56) else Color(0xffdef3db) } else lerp(surface,shell,.35f)
    val selected = if(classic) { if(dark) Color(0xff22554e) else Color(0xffbaefd5) } else lerp(surface,shell,.72f)
    val edge = if(dark) Color(0xff0a1621) else deep
    val text = if(dark) Color(0xfff6ffe9) else deep
    val muted = if(dark) Color(0xffb5cbd0) else Color(0xff47665d)
    val accent = if(dark) mint else skin.focus
    val highlight = if(dark) butter else Color(0xff764209)
    val danger = if(dark) Color(0xffffad9e) else Color(0xff9b302e)
    val positive = accent
    val primary = if(dark) mint else skin.focus
    val onPrimary = if(dark) deep else Color.White
    val card = listOf(surface,surface)
    val button = listOf(raised,raised)
    val action = listOf(primary,primary)
}

internal val LocalMint = staticCompositionLocalOf { MintPalette(false) }

@Composable
internal fun Modifier.plate(fill: Color = panel, pressed:Boolean=false): Modifier {
    val edge = palette.edge
    return this.padding(bottom=3.dp).graphicsLayer {
        translationY = if(pressed) 3.dp.toPx() else 0f
    }.drawBehind {
        if (!pressed) drawRoundRect(edge, Offset(0f,3.dp.toPx()),size,CornerRadius(4.dp.toPx()))
    }.clip(square).background(fill).border(2.dp,edge,square)
}

private val mintCatalogs = java.util.concurrent.ConcurrentHashMap<Int,com.jdjy.updates.Catalog>()

// The interaction source belongs to the real click target. Scrolling cancels
// its press, and a brief release delay keeps even a quick tap visible.
@Composable
internal fun Modifier.mintClick(fill:Color?=null,role:Role=Role.Button,
    longPress:(()->Unit)?=null, longLabel:String?=null, action:()->Unit):Modifier {
    val source=remember { MutableInteractionSource() }
    var pressed by remember { mutableStateOf(false) }
    LaunchedEffect(source) {
        source.interactions.filter { it is PressInteraction }.collectLatest { event ->
            when(event) {
                is PressInteraction.Press -> pressed=true
                is PressInteraction.Cancel -> pressed=false
                is PressInteraction.Release -> { delay(85); pressed=false }
                else -> Unit
            }
        }
    }
    val focused by source.collectIsFocusedAsState()
    val surface=if(fill!=null) plate(if(pressed) lerp(fill,if(palette.dark) Color.White else deep,.16f) else fill,pressed)
        else graphicsLayer { translationY=if(pressed) 2.dp.toPx() else 0f }
            .background(if(pressed) mint.copy(alpha=.28f) else Color.Transparent,square)
    val target = if (focused) surface.border(3.dp, palette.accent, square) else surface
    return if(longPress==null) target.clickable(interactionSource=source,indication=null,role=role,onClick=action)
        else target.combinedClickable(interactionSource=source,indication=null,role=role,
            onLongClickLabel=longLabel,onLongClick=longPress,onClick=action)
}

@Composable
internal fun mintText(value:String):String {
    val config = androidx.compose.ui.platform.LocalConfiguration.current
    val context = androidx.compose.ui.platform.LocalContext.current
    val tag=LocalIdentity.current.tag
    val extra = remember(tag,config.locales) {
        val language=tag.ifEmpty { config.locales.getFirstMatch(arrayOf("zh","ja","en"))?.language.orEmpty() }
        val column = when(language) {
            "en" -> 1
            "ja" -> 2
            else -> 0
        }
        if(column==0) null else mintCatalogs.getOrPut(column) { com.jdjy.updates.Catalog(
            context.assets.open("MintText.tsv").bufferedReader().use { it.readLines() }, column) }
    }
    val translated = extra?.translate(value) ?: value
    return uiText(translated)
}

@Composable
internal fun PixelText(value:String, size:Int=16, color:Color=ink, modifier:Modifier=Modifier,
                       strong:Boolean=false, lines:Int=1, literal:Boolean=false) {
    BasicText(if(literal) value else mintText(value), modifier, maxLines=lines,overflow=TextOverflow.Ellipsis,
        style=TextStyle(fontFamily=mintFont,fontSize=size.sp,lineHeight=(size+5).sp,color=color,
            fontWeight=if(strong) FontWeight.Bold else FontWeight.Normal))
}

// One grid cell is one square pixel, including the small handheld mascot.
private val glyphs = mapOf(
    "home" to "0001000/0011100/0111110/1111111/0110110/0110110/0110110",
    "find" to "0111000/1000100/1000100/1000100/0111000/0000110/0000011",
    "lib" to "1111110/1000011/1000011/1111111/1101011/1101011/1111111",
    "net" to "0110011/0110011/0000000/1111011/1111101/1111101/0000000",
    "me" to "0011100/0011100/0011100/0000000/0111110/1111111/1111111",
    "sun" to "1001001/0000000/0011100/1011101/0011100/0000000/1001001",
    "moon" to "0011100/0110001/1110000/1111000/1111111/0111110/0011100",
    "play" to "0100000/0111000/0111110/0111111/0111110/0111000/0100000",
    "down" to "0001000/0001000/0101010/0011100/0001000/1000001/1111111",
    "clock" to "0111110/1001001/1001001/1001101/1000001/1000001/0111110",
    "plus" to "0000000/0001000/0001000/0111110/0001000/0001000/0000000",
    "star" to "0001000/0011100/1111111/0111110/0011100/0110110/0100010",
    "scan" to "1100011/1000001/0000000/1111111/0000000/1000001/1100011",
).mapValues { it.value.split('/') }

@Composable
internal fun MintIcon(id:String, tint:Color=ink, side:Int=20) {
    if(id=="pet") {
        Image(androidx.compose.ui.res.painterResource(R.drawable.soda_can),null,Modifier.size(side.dp))
        return
    }
    val rows = glyphs.getValue(id)
    Canvas(Modifier.size(side.dp)) {
        val u=kotlin.math.floor(size.width/rows.size).coerceAtLeast(1f)
        val x0=(size.width-u*rows.first().length)/2
        val y0=(size.height-u*rows.size)/2
        rows.forEachIndexed { y,row -> row.forEachIndexed { x,c ->
            if(c!='0') drawRect(tint, Offset(x0+x*u,y0+y*u),Size(u,u))
        } }
    }
}

@Composable
internal fun MintButton(text:String, modifier:Modifier=Modifier, icon:String?=null, fill:Color=panel,
                        action:()->Unit) {
    val color=if(fill==mint || fill==butter) deep else ink
    Row(modifier.mintClick(fill,action=action)
        .heightIn(min=42.dp).padding(horizontal=9.dp,vertical=5.dp),
        verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(6.dp,Alignment.CenterHorizontally)) {
        icon?.let { MintIcon(it,color,17) }
        PixelText(text,15,color,strong=true,lines=2)
    }
}

// A single decoded bitmap per atlas, shared by every visible card and detail sheet.
private val coverSheets=android.util.LruCache<Int,ImageBitmap>(2)

// Shared by all platforms in the arcade, independent of emulator screen geometry.
@Composable
internal fun CartridgeCover(index: Int, modifier: Modifier) {
    MintArt(index, modifier.aspectRatio(3f / 2f))
}

@Composable
internal fun MintArt(index:Int,modifier:Modifier) {
    val covers=index>=4
    val id=if(covers) R.drawable.mint_covers else R.drawable.mint_worlds
    val resources=androidx.compose.ui.platform.LocalContext.current.resources
    val atlas=remember(id) {
        coverSheets.get(id) ?: android.graphics.BitmapFactory.decodeResource(resources,id)
            .asImageBitmap().also { coverSheets.put(id,it) }
    }
    val columns=if(covers) 4 else 2
    val tile=if(covers) index-4 else index
    val inset=if(covers) 3 else 0
    Canvas(modifier.clipToBounds()) {
        val w=atlas.width/columns-2*inset
        val h=atlas.height/columns-2*inset
        val scale=maxOf(size.width/w,size.height/h)
        val dw=kotlin.math.ceil(w*scale).toInt()
        val dh=kotlin.math.ceil(h*scale).toInt()
        drawImage(atlas,IntOffset(tile%columns*(w+2*inset)+inset,tile/columns*(h+2*inset)+inset),IntSize(w,h),
            IntOffset((size.width.toInt()-dw)/2,(size.height.toInt()-dh)/2),
            IntSize(dw,dh),filterQuality=FilterQuality.None)
    }
}

@Composable
internal fun MintHeader(tab:Int, tabs: ((Int)->Unit)? = null, platform:()->Unit) {
    val change=LocalSetAppearance.current
    val dark=palette.dark
    val narrow = androidx.compose.ui.platform.LocalConfiguration.current.screenWidthDp < 340
    Row(Modifier.fillMaxWidth().padding(horizontal=if(narrow) 9.dp else 15.dp,vertical=8.dp),
        verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(if(narrow) 5.dp else 9.dp)) {
        if(!narrow) MintIcon("pet",side=33)
        PixelText(listOf("汽水游戏厅","发现游戏","游戏库","联机中心","我的")[tab],if(narrow) 16 else 21,ink,Modifier.weight(1f),true)
        if (tabs != null) {
            Row(Modifier.fillMaxWidth(.62f), horizontalArrangement=Arrangement.spacedBy(6.dp)) {
                listOf("首页","发现","游戏库","联机","我的").forEachIndexed { i, name ->
                    val active = i == tab
                    Row(Modifier.weight(1f).mintClick(if(active) mint else panel, Role.Tab) { tabs(i) }
                        .semantics { selected = active }.heightIn(min=43.dp),
                        verticalAlignment=Alignment.CenterVertically, horizontalArrangement=Arrangement.Center) {
                        val tint = if(active) deep else ink
                        MintIcon(listOf("home","find","lib","net","me")[i],tint,17)
                        Spacer(Modifier.width(5.dp))
                        PixelText(name,14,tint,strong=active)
                    }
                }
            }
        }
        if(tab==2 || tab==3) MintButton("GBA ▾",action=platform)
        Box(Modifier.mintClick(panel){
            change(if(dark) Appearance.LIGHT else Appearance.DARK)
        }.size(43.dp).semantics { contentDescription=if(dark)"浅色模式" else "夜间模式" }, contentAlignment=Alignment.Center) {
            MintIcon(if(dark)"sun" else "moon")
        }
    }
}

@Composable
internal fun MintNav(tab:Int, select:(Int)->Unit) {
    val edge=palette.edge
    Row(Modifier.fillMaxWidth().background(panel).drawBehind { drawRect(edge,size=Size(size.width,2.dp.toPx())) }
        .padding(horizontal=9.dp,vertical=8.dp), horizontalArrangement=Arrangement.spacedBy(5.dp)) {
        listOf("首页","发现","游戏库","联机","我的").forEachIndexed { i,name ->
            val active=i==tab
            val tint=if(active)deep else ink
            Column(Modifier.weight(1f).then(if(active)Modifier else Modifier.padding(bottom=3.dp))
                .mintClick(if(active) mint else null, Role.Tab){select(i)}.semantics {selected=active}.heightIn(min=51.dp).padding(vertical=5.dp),
                horizontalAlignment=Alignment.CenterHorizontally,verticalArrangement=Arrangement.Center) {
                MintIcon(listOf("home","find","lib","net","me")[i],tint,21)
                PixelText(name,if(androidx.compose.ui.platform.LocalConfiguration.current.screenWidthDp<340) 11 else 13,tint,strong=active)
            }
        }
    }
}
