package com.jdjy.rapidgba

import com.jdjy.theme.*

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

internal val pixelFamily = FontFamily(Font(R.font.mint_pixel))
private val smileyFamily=FontFamily(Font(R.font.smiley_oblique))
internal val displayFace @Composable get() = palette.displayFont=="smiley"
internal val headingFont @Composable get() = if(displayFace) smileyFamily else mintFont
internal val mintFont @Composable get() = if(palette.pixelFont) pixelFamily else FontFamily.SansSerif
internal val mint @Composable get() = palette.key
internal val butter = Color(0xffffce56)
internal val deep = Color(0xff18393a)
internal val square @Composable get() = RoundedCornerShape(palette.radius.dp)

internal val LocalMint = staticCompositionLocalOf { ResolvedTheme(ThemeCatalog.fallback,false,ThemeWindow(360,720,false,"gba")) }

@Composable
internal fun Modifier.plate(fill: Color = panel, pressed:Boolean=false): Modifier {
    val style=palette
    val edge=style.edge
    val depth=style.depth.dp
    return this.padding(bottom=depth).graphicsLayer {
        translationY = if(pressed) depth.toPx() else 0f
    }.drawBehind {
        if (!pressed) drawRoundRect(edge, Offset(0f,depth.toPx()),size,CornerRadius(style.radius.dp.toPx()))
    }.clip(square).themeSurface(style,fill,pressed).border(style.stroke.dp,edge,square)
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
    val target = if (focused) surface.border(palette.ring.dp, palette.focus, square) else surface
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
    val display=strong && displayFace
    val title=display && literal && size>=15
    val night=color.luminance()>.5f
    val shine=if(night) Color(0xff63dfff) else Color(0xff604093)
    val style=TextStyle(fontFamily=if(display) headingFont else mintFont,
        fontSize=(if(title) size+1 else size).sp,lineHeight=(size+5).sp,color=color,
        fontWeight=if(strong && !display) FontWeight.Bold else FontWeight.Normal)
    val decorated=if(title) style.copy(
        brush=Brush.verticalGradient(listOf(color,lerp(color,shine,.32f),color)),
        shadow=Shadow(if(night) Color(0x990e0d34) else Color(0xccffffff),Offset(0f,1.5f),1f),
        letterSpacing=.35.sp) else style
    BasicText(if(literal) value else mintText(value), if(display) modifier.padding(end=2.dp) else modifier, maxLines=lines,overflow=TextOverflow.Ellipsis,
        style=decorated)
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
    if(com.jdjy.theme.Art(id,Modifier.size(side.dp))) return
    if(id=="pet" && !palette.pixel) { ThemeEmblem(side); return }
    if(id=="pet") {
        Image(androidx.compose.ui.res.painterResource(R.drawable.soda_can),null,Modifier.size(side.dp))
        return
    }
    if(!palette.pixel) { ThemeIcon(id,tint,side); return }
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
        if(icon!=null) MintIcon(icon,color,if(palette.artPath==null)17 else 22)
        else if(text.length in 2..12) com.jdjy.theme.ActionMark(text,17)
        if(icon=="play" && text.startsWith("继续游戏 · ") && com.jdjy.theme.WordArt("继续游戏",21))
            PixelText(text.removePrefix("继续游戏 · "),15,color,strong=true,literal=true)
        else if(!com.jdjy.theme.WordArt(text,20)) PixelText(text,15,color,strong=true,lines=2)
    }
}

// Shared by all platforms in the arcade, independent of emulator screen geometry.
@Composable
internal fun CartridgeCover(index: Int, modifier: Modifier) {
    MintArt(index, modifier.aspectRatio(3f / 2f))
}

@Composable
internal fun MintArt(index:Int,modifier:Modifier) {
    ArcadeImage(localCoverKey(index),modifier)
}

@Composable
internal fun MintHeader(tab:Int, tabs: ((Int)->Unit)? = null, platform:()->Unit) {
    val change=LocalSetAppearance.current
    val dark=palette.dark
    val narrow = androidx.compose.ui.platform.LocalConfiguration.current.screenWidthDp < 340
    Row(Modifier.fillMaxWidth().padding(horizontal=if(narrow) 9.dp else 15.dp,vertical=8.dp),
        verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(if(narrow) 5.dp else 9.dp)) {
        val heading=listOf("汽水游戏厅","发现游戏","游戏库","联机中心","我的")[tab]
        if(!narrow && !com.jdjy.theme.hasWordArt(heading)) MintIcon("pet",side=33)
        if(!com.jdjy.theme.WordArt(heading,32,Modifier.weight(1f)))
            PixelText(heading,if(narrow) 16 else 21,ink,Modifier.weight(1f),true)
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
                        if(!com.jdjy.theme.WordArt(name,18)) PixelText(name,14,tint,strong=active)
                    }
                }
            }
        }
        if(tabs==null && tab!=2 && tab!=3 && !narrow && !palette.pixel && palette.artPath==null)
            Box(Modifier.size(105.dp,43.dp).clip(square).themeBackground(poster=true))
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
    Row(Modifier.fillMaxWidth().themeSurface(palette,panel).drawBehind { drawRect(edge,size=Size(size.width,2.dp.toPx())) }
        .padding(horizontal=9.dp,vertical=8.dp), horizontalArrangement=Arrangement.spacedBy(5.dp)) {
        listOf("首页","发现","游戏库","联机","我的").forEachIndexed { i,name ->
            val active=i==tab
            val tint=if(active)deep else ink
            Column(Modifier.weight(1f).then(if(active)Modifier else Modifier.padding(bottom=palette.depth.dp))
                .mintClick(if(active) mint else null, Role.Tab){select(i)}.semantics {selected=active}.heightIn(min=51.dp).padding(vertical=5.dp),
                horizontalAlignment=Alignment.CenterHorizontally,verticalArrangement=Arrangement.Center) {
                MintIcon(listOf("home","find","lib","net","me")[i],tint,if(palette.artPath!=null)29 else 21)
                if(!com.jdjy.theme.WordArt(name,19)) PixelText(name,if(androidx.compose.ui.platform.LocalConfiguration.current.screenWidthDp<340) 11 else 13,tint,strong=active)
            }
        }
    }
}
