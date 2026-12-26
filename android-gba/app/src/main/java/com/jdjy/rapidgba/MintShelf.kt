package com.jdjy.rapidgba

import android.content.Context
import android.net.Uri
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.grid.*
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.*
import kotlinx.coroutines.*
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import java.util.Locale

internal data class MintGame(
    val file:String, val title:String, val art:Int, val local:Cartridge?=null,
    val url:String?=null, val bytes:Long=-1, val category:String="GBA"
) {
    val valid get() = bytes == -1L || bytes in 192L..33554432L
    val size get() = if(bytes<=0) "ROM" else String.format(Locale.ROOT,"%.1f MiB",bytes/1048576.0)
    val key get() = local?.uri?.toString() ?: url.orEmpty()
}
private val farm = MintGame(defaultRomUrl.substringAfterLast('/'),"牧场物语 · 矿石镇的伙伴们",0,
    url=defaultRomUrl,category="经营")
// The current Violet endpoint describes one cartridge. A games array can extend the
// same response. Only plain file names under the existing ROM directory are accepted.
internal fun parseMintCatalog(text:String):List<MintGame> {
    val body=JSONObject(text)
    val entries=body.optJSONArray("games")
    if(entries==null) {
        val size=body.getLong("bytes")
        require(size in 192L..33554432L)
        return listOf(farm.copy(bytes=size))
    }
    return (0 until minOf(entries.length(),256)).mapNotNull { i ->
        val o=entries.optJSONObject(i) ?: return@mapNotNull null
        if(o.optString("platform","GBA")!="GBA")return@mapNotNull null
        val file=o.optString("filename")
        val size=o.optLong("bytes",-1)
        if(file.length !in 5..160 || !file.endsWith(".gba",true) ||
            file.any { it in "/\\?#%" || it.isISOControl() } || size !in 192L..33554432L) return@mapNotNull null
        val title=o.optString("title").trim().take(80).ifEmpty { file.dropLast(4) }
        MintGame(file,title,
            mintCover(file,title,o.optInt("art",-1)),url=defaultRomUrl.substringBeforeLast('/')+"/"+file,
            bytes=size,category=o.optString("category","GBA").take(10))
    }.distinctBy { it.file }.also { require(it.isNotEmpty()) }
}
private fun readMintCatalog():List<MintGame>{
    val http=URL(defaultRomUrl.substringBefore("/roms/")+"/api/v1/cartridge").openConnection() as HttpURLConnection
    try {
        http.connectTimeout=4000
        http.readTimeout=5000
        http.instanceFollowRedirects=false
        require(http.responseCode==200)
        val text=http.inputStream.bufferedReader().use { reader ->
            val buf=CharArray(4096)
            buildString {
                while(true){
                    val n=reader.read(buf)
                    if(n<0)break
                    require(length+n<=131072)
                    append(buf,0,n)
                }
            }
        }
        return parseMintCatalog(text)
    } finally { http.disconnect() }
}

internal class ShelfActions(
    val folder:()->Unit, val scan:()->Unit, val pick:()->Unit, val receive:()->Unit,
    val download:(String?)->Unit, val refresh:()->Unit, val manage:(Cartridge)->Unit,
    val launch:(Uri)->Unit, val navigate:(Int)->Unit
)

@Composable
internal fun CoreChooser(close:()->Unit) {
    val prefs=LocalContext.current.getSharedPreferences("library",0)
    val auto=prefs.getBoolean("mintCoreAuto",true)
    ConsoleDialog(close){
        ConsolePanel {
            Label("模拟器核心",20,ink,true)
            Label("GBA 当前内置 mGBA 0.10.5。自动模式会使用平台推荐的核心。",14,sub)
            listOf("自动选择","固定使用 mGBA 0.10.5").forEachIndexed { i,name ->
                MintButton(name,Modifier.fillMaxWidth(),"lib",if(auto==(i==0)) mint else panel){
                    prefs.edit().putBoolean("mintCoreAuto",i==0).apply()
                    close()
                }
            }
            MenuAction("返回",onClick=close)
        }
    }
}

@Composable
private fun ShelfSearch(query:String,change:(String)->Unit){
    Row(Modifier.fillMaxWidth().plate().heightIn(min=47.dp).padding(horizontal=12.dp),
        verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(10.dp)){
        MintIcon("find",sub,19)
        BasicTextField(query,change,Modifier.weight(1f),singleLine=true,
            keyboardOptions=androidx.compose.foundation.text.KeyboardOptions(imeAction=ImeAction.Search),
            textStyle=TextStyle(fontFamily=mintFont,fontSize=16.sp,color=ink),cursorBrush=SolidColor(accent),
            decorationBox={ field ->
                Box { if(query.isEmpty())PixelText("搜索游戏名称或类型",15,sub); field() }
            })
        if(query.isNotEmpty()) Box(Modifier.mintClick{change("")}.padding(9.dp)){PixelText("清空",14,accent)}
    }
}

@Composable
private fun GameHeading(name:String,more:String="",action:()->Unit={}){
    Row(Modifier.fillMaxWidth().heightIn(min=36.dp),verticalAlignment=Alignment.CenterVertically){
        PixelText(name,17,ink,Modifier.weight(1f),true)
        if(more.isNotEmpty()) Box(Modifier.mintClick(action=action).padding(7.dp)){
            PixelText(mintText(more)+" ›",14,accent)
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun GameCard(game:MintGame, favorite:Boolean, open:()->Unit, manage:()->Unit) {
    Column(Modifier.fillMaxWidth().mintClick(panel,longPress=manage,longLabel="游戏管理",action=open)){
        CartridgeCover(game.art,Modifier.fillMaxWidth())
        Column(Modifier.padding(10.dp),verticalArrangement=Arrangement.spacedBy(4.dp)){
            PixelText(game.title,16,ink,strong=true,lines=2,literal=true)
            Row(verticalAlignment=Alignment.CenterVertically) {
                PixelText(if(!game.valid)"文件大小异常" else if(game.local!=null)game.size
                    else game.category+" · "+game.size,13,sub,Modifier.weight(1f))
                if(favorite) MintIcon("star",palette.highlight,16)
                MintIcon(if(game.local!=null)"play" else "down",accent,16)
            }
        }
    }
}

@Composable
internal fun MintShelf(
    tab:Int,games:List<Cartridge>,last:String?,ready:Boolean,pending:Boolean,
    message:String,external:String,cancelExternal:()->Unit,actions:ShelfActions,modifier:Modifier
) {
    val ctx=LocalContext.current
    val prefs=remember(ctx){ctx.getSharedPreferences("mintShelf",Context.MODE_PRIVATE)}
    var favorites by remember { mutableStateOf(prefs.getStringSet("stars",emptySet()).orEmpty().toSet()) }
    var catalog by remember { mutableStateOf(listOf(farm)) }
    var offline by remember {mutableStateOf(false)}
    var revision by remember {mutableIntStateOf(0)}
    LaunchedEffect(revision) {
        try {
            catalog=withContext(Dispatchers.IO){readMintCatalog()}
            offline=false
        } catch(e:CancellationException){throw e}
        catch(_:Exception){offline=true}
    }
    var query by rememberSaveable(tab){mutableStateOf("")}
    var onlyStars by rememberSaveable(tab){mutableStateOf(false)}
    var details by remember(tab){mutableStateOf<MintGame?>(null)}
    var core by remember {mutableStateOf(false)}
    val list=key(tab){rememberLazyGridState()}
    val aliases=remember(ctx){ctx.getSharedPreferences("displayNames",0)}
    var aliasRevision by remember { mutableIntStateOf(0) }
    DisposableEffect(aliases) {
        val listener=android.content.SharedPreferences.OnSharedPreferenceChangeListener { _,_ -> aliasRevision++ }
        aliases.registerOnSharedPreferenceChangeListener(listener)
        onDispose { aliases.unregisterOnSharedPreferenceChangeListener(listener) }
    }
    val local=remember(games,catalog,aliasRevision){
        val byName=catalog.associateBy{it.file}
        games.map { cart ->
            val remote=byName[cart.name]
            val title=aliases.getString(cart.uri.toString(),null)?:cart.name.dropLast(4)
            MintGame(cart.name,title,
                mintCover(cart.name,title,remote?.art),cart,remote?.url,cart.bytes,remote?.category?:"本地")
        }
    }
    val remote=catalog.filter { c -> local.none{it.file.equals(c.file,true)} }
    val all=local+remote
    val recent=local.firstOrNull{it.valid && it.local?.uri.toString()==last}
    val hero=recent?:local.firstOrNull{it.valid}?:remote.firstOrNull()?:farm
    fun favorite(item:MintGame)=item.file in favorites
    val shown=when(tab){
        0 -> all.filter { it.key!=hero.key }.take(4)
        2 -> local
        else -> all
    }.filter { (!onlyStars || favorite(it)) && matchesGame(it,query) }
    LaunchedEffect(query,onlyStars){list.scrollToItem(0)}
    LazyVerticalGrid(GridCells.Adaptive(144.dp),modifier, state=list,
        contentPadding=PaddingValues(start=15.dp,end=15.dp,top=4.dp,bottom=20.dp),
        horizontalArrangement=Arrangement.spacedBy(12.dp),verticalArrangement=Arrangement.spacedBy(12.dp)){
        if(external.isNotEmpty())item(span={GridItemSpan(maxLineSpan)}){ConsolePanel{
            Label(external,14,palette.highlight)
            MintButton("取消打开",action=cancelExternal)
        }}
        if(message.isNotBlank())item(span={GridItemSpan(maxLineSpan)}){Label(message,14,palette.highlight)}
        if(tab==0){
            item(span={GridItemSpan(maxLineSpan)}){
                Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(8.dp)){
                    MintIcon("clock",side=18)
                    PixelText(if(recent!=null)"继续游戏" else if(hero.local!=null)"我的卡带" else "推荐卡带",17,ink,Modifier.weight(1f),true)
                    MintButton("搜游戏",icon="find"){actions.navigate(1)}
                }
            }
            item(span={GridItemSpan(maxLineSpan)}){
                BoxWithConstraints(Modifier.fillMaxWidth()){
                    val wide = maxWidth >= 560.dp
                    val cover: @Composable (Modifier) -> Unit = { frame ->
                        Box(frame.mintClick{details=hero}) {
                            CartridgeCover(hero.art, Modifier.fillMaxWidth())
                            PixelText(if(hero.local==null)"GBA  ·  在线" else "GBA  ·  本地",13,Color.White,
                                Modifier.padding(10.dp).background(Color(0xe51a243b)).padding(horizontal=9.dp,vertical=5.dp))
                        }
                    }
                    val info: @Composable (Modifier) -> Unit = { frame ->
                        Column(frame.mintClick{details=hero},verticalArrangement=Arrangement.spacedBy(4.dp)){
                            PixelText(hero.title,if(wide) 24 else 18,ink,strong=true,lines=2,literal=true)
                            PixelText(if(recent!=null)"上次游玩 · "+hero.size else hero.category+" · "+hero.size,14,sub)
                        }
                    }
                    val play: @Composable (Modifier) -> Unit = { frame ->
                        MintButton(if(hero.local==null)"详情" else if(recent!=null)"继续" else "启动",
                            frame,if(hero.local==null)"down" else "play",mint){
                            if(hero.local!=null)actions.launch(hero.local.uri) else details=hero
                        }
                    }
                    val links: @Composable () -> Unit = {
                        Row(horizontalArrangement=Arrangement.spacedBy(10.dp)){
                            MintButton("我的卡带",Modifier.weight(1f),"lib"){actions.navigate(2)}
                            MintButton("联机中心",Modifier.weight(1f),"net",butter){actions.navigate(3)}
                        }
                    }
                    if(wide) {
                        val artWidth = minOf(maxWidth * .44f, 440.dp)
                        Row(Modifier.fillMaxWidth().plate(),verticalAlignment=Alignment.CenterVertically) {
                            cover(Modifier.width(artWidth))
                            Column(Modifier.weight(1f).padding(18.dp),verticalArrangement=Arrangement.spacedBy(14.dp)){
                                info(Modifier.fillMaxWidth())
                                play(Modifier.fillMaxWidth())
                                links()
                            }
                        }
                    } else {
                        Column(verticalArrangement=Arrangement.spacedBy(12.dp)) {
                            Column(Modifier.fillMaxWidth().plate()) {
                                cover(Modifier.fillMaxWidth())
                                Row(Modifier.fillMaxWidth().padding(12.dp),verticalAlignment=Alignment.CenterVertically,
                                    horizontalArrangement=Arrangement.spacedBy(8.dp)){
                                    info(Modifier.weight(1f))
                                    play(Modifier)
                                }
                            }
                            links()
                        }
                    }
                }
            }
            if(!ready || local.isEmpty())item(span={GridItemSpan(maxLineSpan)}){
                Column(verticalArrangement=Arrangement.spacedBy(9.dp)){
                    GameHeading("本地游戏","游戏库"){ actions.navigate(2) }
                    if(!ready)MintButton("选择已有游戏目录",Modifier.fillMaxWidth(),"plus",mint,actions.folder)
                    Row(horizontalArrangement=Arrangement.spacedBy(9.dp)){
                        MintButton("扫描游戏",Modifier.weight(1f),"find",action=actions.scan)
                        MintButton("扫码接收",Modifier.weight(1f),"scan",action=actions.receive)
                    }
                    Label("可离线使用本地 ROM。首次导入时选择保存目录，已有游戏和存档不必重新下载。",14,sub)
                }
            }
            if(shown.isNotEmpty())item(span={GridItemSpan(maxLineSpan)}){GameHeading("更多游戏","全部游戏"){actions.navigate(1)}}
        } else {
            item(span={GridItemSpan(maxLineSpan)}){ShelfSearch(query){query=it}}
            if(tab==2)item(span={GridItemSpan(maxLineSpan)}){
                Column(verticalArrangement=Arrangement.spacedBy(9.dp)){
                    if(!ready)MintButton("选择游戏目录",Modifier.fillMaxWidth(),"lib",mint,actions.folder)
                    Row(horizontalArrangement=Arrangement.spacedBy(9.dp)){
                        MintButton("扫描游戏",Modifier.weight(1f),"find",mint,actions.scan)
                        MintButton("导入文件",Modifier.weight(1f),"plus",action=actions.pick)
                    }
                    Row(horizontalArrangement=Arrangement.spacedBy(9.dp)){
                        MintButton("扫码接收",Modifier.weight(1f),"scan",action=actions.receive)
                        MintButton("链接下载",Modifier.weight(1f),"down"){actions.download(null)}
                    }
                    Label("可导入 GBA、ZIP、SAV 和 STATE。长按游戏管理存档、录像和分享。",13,sub)
                }
            }
            item(span={GridItemSpan(maxLineSpan)}){
                Column(verticalArrangement=Arrangement.spacedBy(7.dp)){
                    Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(8.dp)){
                        PixelText(if(pending)"加载中…" else (if(tab==2)"本地" else "全部")+" · "+shown.size,16,ink,Modifier.weight(1f),true)
                        MintButton("收藏",icon="star",fill=if(onlyStars)butter else panel){onlyStars=!onlyStars}
                        MintButton("刷新"){revision++;actions.refresh()}
                    }
                    if(tab==1){
                        MintButton("从链接下载",Modifier.fillMaxWidth(),"down"){actions.download(null)}
                        if(offline)Label("目录服务暂不可用，仍可使用本地游戏和内置链接。",13,sub)
                    }
                    if(shown.isEmpty()&&!pending)Label(if(onlyStars)"暂无收藏，打开游戏详情可收藏。" else if(query.isNotEmpty())"没有找到匹配的游戏。" else "游戏库还是空的，试试扫描或导入。",14,sub)
                }
            }
        }
        items(shown,key={it.key}){game ->
            GameCard(game,favorite(game),{ details=game },{
                if(game.local!=null)actions.manage(game.local) else details=game
            })
        }
    }
    details?.let { item ->
        val game=all.firstOrNull{it.key==item.key}?:item
        ConsoleDialog({details=null}){
            ConsolePanel {
                Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
                    CartridgeCover(game.art,Modifier.widthIn(max=280.dp).fillMaxWidth().clip(square))
                }
                Label(game.title,20,ink,true,literal=true)
                Label("GBA · "+game.size+" · "+if(game.local==null)"在线卡带" else "本地卡带",14,sub)
                if(!game.valid)Label("文件大小异常，最大支持 32 MiB",14,palette.danger)
                else if(game.local!=null)MintButton("开始游戏",Modifier.fillMaxWidth(),"play",mint){
                    details=null;actions.launch(game.local.uri)
                } else MintButton("下载游戏",Modifier.fillMaxWidth(),"down",mint){
                    details=null;actions.download(game.url)
                }
                Row(horizontalArrangement=Arrangement.spacedBy(8.dp)){
                    MintButton(if(favorite(game))"取消收藏" else "收藏",Modifier.weight(1f),"star"){
                        favorites=if(favorite(game))favorites-game.file else favorites+game.file
                        prefs.edit().putStringSet("stars",favorites).apply()
                    }
                    MintButton("联机中心",Modifier.weight(1f),"net"){details=null;actions.navigate(3)}
                }
                MintButton("模拟器核心 · mGBA",Modifier.fillMaxWidth(),"lib"){core=true}
                if(game.local!=null)MintButton("管理游戏、存档与录像",Modifier.fillMaxWidth()){details=null;actions.manage(game.local)}
                MenuAction("返回"){details=null}
            }
        }
    }
    if(core)CoreChooser{core=false}
}
