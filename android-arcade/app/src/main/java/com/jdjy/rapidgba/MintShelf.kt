package com.jdjy.rapidgba

import android.content.Context
import com.jdjy.download.*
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
    val valid get() = bytes == -1L || supportedRomSize(bytes)
    val size get() = if(bytes<=0) "ROM" else String.format(Locale.ROOT,"%.1f MiB",bytes/1048576.0)
    val key get() = local?.uri?.toString() ?: url.orEmpty()
}
private val farm = MintGame(sodaRomUrl.substringAfterLast('/'),"牧场物语 · 矿石镇的伙伴们【汽水版】",0,
    url=sodaRomUrl,category="经营")
private val remake = MintGame(remakeRomUrl.substringAfterLast('/'),"牧场物语 · 矿石镇的伙伴们（重制版）",0,
    url=remakeRomUrl,bytes=8L shl 20,category="经营")

internal fun withGbaPresets(entries:List<MintGame>):List<MintGame> =
    (listOf(remake) + entries + farm).distinctBy { it.file.lowercase(Locale.ROOT) }

// The current Violet endpoint describes one cartridge. A games array can extend the
// same response. Only plain file names under the existing ROM directory are accepted.
internal fun parseMintCatalog(text:String):List<MintGame> {
    val body=JSONObject(text)
    val entries=body.optJSONArray("games")
    if(entries==null) {
        val size=body.getLong("bytes")
        require(supportedRomSize(size))
        return listOf(farm.copy(bytes=size))
    }
    return (0 until minOf(entries.length(),256)).mapNotNull { i ->
        val o=entries.optJSONObject(i) ?: return@mapNotNull null
        if(o.optString("platform","GBA")!="GBA")return@mapNotNull null
        val file=o.optString("filename")
        val size=o.optLong("bytes",-1)
        if(file.length !in 5..160 || !file.endsWith(".gba",true) ||
            file.any { it in "/\\?#%" || it.isISOControl() } || !supportedRomSize(size)) return@mapNotNull null
        val title=o.optString("title").trim().take(80).ifEmpty { file.dropLast(4) }
        MintGame(file,title,
            mintCover(file,title,o.optInt("art",-1)),url=sodaRomUrl.substringBeforeLast('/')+"/"+file,
            bytes=size,category=o.optString("category","GBA").take(10))
    }.distinctBy { it.file }.also { require(it.isNotEmpty()) }
}
private fun readMintCatalog():List<MintGame>{
    val http=URL(sodaRomUrl.substringBefore("/roms/")+"/api/v1/cartridge").openConnection() as HttpURLConnection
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
    val download:(String?)->Unit, val refresh:()->Unit, val manage:(Cartridge)->Unit, val deleteRom:(Cartridge)->Unit,
    val update:(Cartridge,String)->Unit, val launch:(Uri)->Unit, val navigate:(Int)->Unit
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
internal fun ShelfSearch(query:String,change:(String)->Unit){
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
private fun GameHeading(layout:CardLayout,name:String,more:String="",action:()->Unit={}){
    Row(Modifier.fillMaxWidth().heightIn(min=36.dp),verticalAlignment=Alignment.CenterVertically){
        if(!com.jdjy.theme.WordArt(name,26,Modifier.weight(1f))) PixelText(name,17,ink,Modifier.weight(1f),true)
        if(more.isNotEmpty()) Box(Modifier.mintClick(action=action).padding(7.dp)){
            if(!com.jdjy.theme.WordArt(more,21)) PixelText(mintText(more)+" ›",14,accent)
        }
        LayoutButton(layout)
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun GameCard(game:MintGame, single:Boolean, favorite:Boolean, open:()->Unit, manage:()->Unit) {
    GameCardFrame(Modifier.mintClick(panel,longPress=manage,longLabel="游戏管理",action=open),"GBA",single,{
        CartridgeCover(game.art,Modifier.fillMaxWidth())
    }) {
        PixelText(game.title,16,ink,strong=true,lines=2,literal=true)
        Row(verticalAlignment=Alignment.CenterVertically) {
            Box(Modifier.weight(1f)) { CardTag(game.category) }
            if(favorite) MintIcon("star",palette.highlight,16)
            MintIcon(if(game.local!=null)"play" else "down",accent,16)
        }
        PixelText(if(!game.valid)"文件大小异常" else game.size,13,sub)
    }
}

@Composable
private fun SearchRow(query:String, layout:CardLayout, change:(String)->Unit) {
    Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(8.dp)) {
        Box(Modifier.weight(1f)) { ShelfSearch(query,change) }
        LayoutButton(layout)
    }
}

@Composable
internal fun MintShelf(
    tab:Int,stack:ArrayList<String>,navigate:(ArrayList<String>)->Unit,games:List<Cartridge>,last:String?,ready:Boolean,pending:Boolean,
    message:String,external:String,cancelExternal:()->Unit,actions:ShelfActions,modifier:Modifier
) {
    val ctx=LocalContext.current
    val layout=rememberCardLayout()
    val prefs=remember(ctx){ctx.getSharedPreferences("mintShelf",Context.MODE_PRIVATE)}
    var favorites by remember { mutableStateOf(prefs.getStringSet("stars",emptySet()).orEmpty().toSet()) }
    var catalog by remember { mutableStateOf(withGbaPresets(emptyList())) }

    var revision by remember {mutableIntStateOf(0)}
    LaunchedEffect(revision) {
        try {
            catalog=withContext(Dispatchers.IO){withGbaPresets(readMintCatalog())}
        } catch(e:CancellationException){throw e}
        catch(_:Exception){ /* Offline fallback keeps existing links. */ }
    }
    var query by rememberSaveable(tab){mutableStateOf("")}
    var onlyStars by rememberSaveable(tab){mutableStateOf(false)}
    val pages=androidx.compose.runtime.saveable.rememberSaveableStateHolder()
    fun pop(){
        pages.removeState(stack.size)
        navigate(ArrayList(stack.dropLast(1)))
    }
    fun push(id:String){ navigate(ArrayList(stack+id)) }
    androidx.activity.compose.BackHandler(stack.isNotEmpty()){pop()}
    var choosing by remember { mutableStateOf(false) }
    var core by remember {mutableStateOf(false)}
    val list=key(tab){rememberLazyGridState()}
    val aliases=remember(ctx){ctx.getSharedPreferences("displayNames",0)}
    var aliasRevision by remember { mutableIntStateOf(0) }
    DisposableEffect(aliases) {
        val listener=android.content.SharedPreferences.OnSharedPreferenceChangeListener { _,_ -> aliasRevision++ }
        aliases.registerOnSharedPreferenceChangeListener(listener)
        onDispose { aliases.unregisterOnSharedPreferenceChangeListener(listener) }
    }
    val origin=ctx.gameSources()
    DisposableEffect(origin) {
        val listener=android.content.SharedPreferences.OnSharedPreferenceChangeListener { _,_ -> aliasRevision++ }
        origin.registerOnSharedPreferenceChangeListener(listener)
        onDispose { origin.unregisterOnSharedPreferenceChangeListener(listener) }
    }
    val tree=ctx.getSharedPreferences("library",0).getString("tree",null)?.let(Uri::parse)
    fun source(name:String)=origin.getString(originKey("GBA",tree,name),null)
    var entries by remember { mutableStateOf(emptyList<Entry>()) }

    var filter by rememberSaveable { mutableStateOf("") }
    var kind by rememberSaveable { mutableIntStateOf(0) }
    var likes by remember { mutableStateOf(prefs.getStringSet("likes",emptySet()).orEmpty().toSet()) }
    LaunchedEffect(revision) {
        if(entries.isEmpty()) entries=withContext(Dispatchers.IO) { storeEntries(ctx,true) }
        try { entries=withContext(Dispatchers.IO) { storeEntries(ctx,false) } }
        catch(e:CancellationException){throw e}
        catch(_:Exception){ /* Keep bundled entries available offline. */ }
    }
    val results=entries.filter { e -> tab==0 || ((filter.isEmpty() || e.system==filter) &&
        (e.title+" "+e.genre+" "+e.system).contains(query.trim().replace("口袋妖怪","宝可梦"),true) && (!onlyStars || e.id in likes)) }
    val local=remember(games,catalog,aliasRevision,tree,revision){
        val byName=catalog.associateBy{it.file}
        games.map { cart ->
            val remote=byName[cart.name]
            val title=aliases.getString(cart.uri.toString(),null)?:cart.name.dropLast(4)
            MintGame(cart.name,title,
                mintCover(cart.name,title,remote?.art),cart,source(cart.name),cart.bytes,if(source(cart.name)!=null)"已下载" else "本地导入")
        }
    }
    val remote=catalog.filter { c -> local.none{it.file.equals(c.file,true)} }
    val all=local+remote
    val recent=local.firstOrNull{it.valid && it.local?.uri.toString()==last}
    fun favorite(item:MintGame)=item.file in favorites
    val shown=when(tab){
        0 -> emptyList()
        2 -> local.filter { kind==0 || (kind==1)==(it.url!=null) }
        else -> if(filter.isEmpty() || filter=="GBA") remote else emptyList()
    }.filter { (!onlyStars || favorite(it)) && matchesGame(it,query) }
    LaunchedEffect(query,onlyStars,filter,kind){list.scrollToItem(0)}
    if(choosing) ConsoleDialog({choosing=false}){
        ConsolePanel {
            Label("选择平台",18,ink,true)
            MenuAction("全部",filter.isEmpty()){filter="";choosing=false}
            for(row in systems.chunked(2)) MenuRow {
                for(id in row) MenuTile(id,filter==id){filter=id;choosing=false}
            }
            MenuAction("返回"){choosing=false}
        }
    }
    val wideLibrary = androidx.compose.ui.platform.LocalConfiguration.current.screenWidthDp >= 840
    if(stack.isEmpty()) LazyVerticalGrid(if(layout.single) GridCells.Fixed(1) else GridCells.Adaptive(cardMinimum()),modifier, state=list,
        contentPadding=PaddingValues(start=15.dp,end=15.dp,top=4.dp,bottom=20.dp),
        horizontalArrangement=Arrangement.spacedBy(12.dp),verticalArrangement=Arrangement.spacedBy(12.dp)){
        if(external.isNotEmpty())item(span={GridItemSpan(maxLineSpan)}){ConsolePanel{
            Label(external,14,palette.highlight)
            MintButton("取消打开",action=cancelExternal)
        }}
        if(message.isNotBlank())item(span={GridItemSpan(maxLineSpan)}){Label(message,14,palette.highlight)}
        if(tab==0 || tab==1){
            if(tab==0){
                item(span={GridItemSpan(maxLineSpan)}) { Spotlight(entries){push(it.id)} }
                item(span={GridItemSpan(maxLineSpan)}) { SystemTiles { filter=it; actions.navigate(1) } }
                if(recent!=null)item(span={GridItemSpan(maxLineSpan)}) {
                    MintButton(mintText("继续游戏")+" · "+recent.title,Modifier.fillMaxWidth(),"play",mint) {
                        actions.launch(recent.local!!.uri)
                    }
                }
                item(span={GridItemSpan(maxLineSpan)}) { GameHeading(layout,"精选推荐","全部游戏"){filter="";actions.navigate(1)} }
            } else {
                item(span={GridItemSpan(maxLineSpan)}) { SearchRow(query,layout){query=it} }
                item(span={GridItemSpan(maxLineSpan)}) {
                    Column(verticalArrangement=Arrangement.spacedBy(8.dp)) {
                        val select=com.jdjy.arcade.LocalSelectPlatform.current
                        Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(6.dp)){
                            MintButton((filter.ifEmpty { mintText("全部") })+" ▾",Modifier.weight(1.25f),fill=mint){choosing=true}
                            MintButton("点赞",Modifier.weight(1f),fill=if(onlyStars)butter else panel){onlyStars=!onlyStars}
                            MintButton("刷新",Modifier.weight(1f)){revision++}
                            if(filter.isNotEmpty()) MintButton("游戏库",Modifier.weight(1.15f),fill=butter) {
                                if(filter=="GBA")actions.navigate(2)
                                else select(com.jdjy.arcade.platforms.first { it.id.equals(filter,true) })
                            }
                        }
                        if(results.isEmpty() && entries.isNotEmpty()) Label("没有找到匹配的游戏。",14,sub)
                        else Label(mintText("精选推荐")+" · "+results.size,16,ink,true)
                    }
                }
                if(shown.isNotEmpty() && !onlyStars)item(span={GridItemSpan(maxLineSpan)}){
                    Row(Modifier.horizontalScroll(rememberScrollState()),horizontalArrangement=Arrangement.spacedBy(8.dp)){
                        for(game in shown) MintButton(mintText("下载")+" · "+game.title,icon="down"){push(game.key)}
                    }
                }
            }
            items(results,key={it.id}){game -> StoreCard(game,layout.single){push(game.id)} }
        } else {
            item(span={GridItemSpan(maxLineSpan)}) {
                val search: @Composable () -> Unit = { SearchRow(query,layout){query=it} }
                val sources: @Composable () -> Unit = {
                    Row(horizontalArrangement=Arrangement.spacedBy(6.dp)){
                        listOf("全部","已下载","本地导入").forEachIndexed { index,label ->
                            MintButton(label,Modifier.weight(1f),fill=if(kind==index)mint else panel){kind=index}
                        }
                    }
                }
                if (tab != 2) search()
                else if (wideLibrary) Row(horizontalArrangement=Arrangement.spacedBy(12.dp)) {
                    Box(Modifier.weight(1f)) { search() }
                    Box(Modifier.weight(1f)) { sources() }
                } else Column(verticalArrangement=Arrangement.spacedBy(9.dp)) { search(); sources() }
            }
            if(tab==2)item(span={GridItemSpan(maxLineSpan)}){
                Column(verticalArrangement=Arrangement.spacedBy(9.dp)){
                    if(!ready)MintButton("选择游戏目录",Modifier.fillMaxWidth(),"lib",mint,actions.folder)
                    val local: @Composable RowScope.() -> Unit = {
                        MintButton("扫描游戏",Modifier.weight(1f),"find",mint,actions.scan)
                        MintButton("导入文件",Modifier.weight(1f),"plus",action=actions.pick)
                    }
                    val remote: @Composable RowScope.() -> Unit = {
                        MintButton("扫码接收",Modifier.weight(1f),"scan",action=actions.receive)
                        MintButton("链接下载",Modifier.weight(1f),"down"){actions.download(null)}
                    }
                    Row(horizontalArrangement=Arrangement.spacedBy(9.dp)){ local(); if (wideLibrary) remote() }
                    if (!wideLibrary) Row(horizontalArrangement=Arrangement.spacedBy(9.dp),content=remote)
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
                    if(shown.isEmpty()&&!pending)Label(if(onlyStars)"暂无收藏，打开游戏详情可收藏。" else if(query.isNotEmpty())"没有找到匹配的游戏。" else "游戏库还是空的，试试扫描或导入。",14,sub)
                }
            }
        }
        if(tab==2)items(shown,key={it.key}){game ->
            GameCard(game,layout.single,favorite(game),{ push(game.key) },{
                if(game.local!=null)actions.manage(game.local) else push(game.key)
            })
        }
    }
    stack.lastOrNull()?.let { id ->
        pages.SaveableStateProvider(stack.size) {
            val e=entries.find { it.id==id }
            val game=all.find { it.key==id }
            when {
                e!=null -> StoreDetail(e,entries,likes,{
                    likes=if(e.id in likes) likes-e.id else likes+e.id
                    prefs.edit().putStringSet("likes",likes).apply()
                },{push(it.id)},::pop)
                game!=null -> GameDetailPage(game.title,::pop,{
                    if(!game.valid)Label("支持常规 GBA 和 64 MiB 扩容卡带",14,palette.danger)
                    else if(game.local!=null)MintButton("开始游戏",Modifier.fillMaxWidth(),"play",mint){
                        pop();actions.launch(game.local.uri)
                    } else MintButton("下载游戏",Modifier.fillMaxWidth(),"down",mint){
                        pop();actions.download(game.url)
                    }
                }){
                    BoxWithConstraints(Modifier.fillMaxWidth()) {
                        val actionsPanel: @Composable () -> Unit = {
                            Column(verticalArrangement=Arrangement.spacedBy(12.dp)) {
                                Label(game.title,21,ink,true,literal=true)
                                Label("GBA · "+game.size+" · "+if(game.local==null) "在线卡带" else mintText(game.category),15,accent,true)
                                Row(horizontalArrangement=Arrangement.spacedBy(8.dp)){
                                    MintButton(if(favorite(game))"取消收藏" else "收藏",Modifier.weight(1f),"star"){
                                        favorites=if(favorite(game))favorites-game.file else favorites+game.file
                                        prefs.edit().putStringSet("stars",favorites).apply()
                                    }
                                    MintButton("联机中心",Modifier.weight(1f),"net"){pop();actions.navigate(3)}
                                }
                                MintButton("模拟器核心 · mGBA",Modifier.fillMaxWidth(),"lib"){core=true}
                                if(game.local!=null && game.url!=null) MintButton("从原始URL更新",Modifier.fillMaxWidth(),"down"){
                                    pop(); actions.update(game.local,game.url)
                                }
                                if(game.local!=null)MintButton("管理游戏、存档与录像",Modifier.fillMaxWidth()){pop();actions.manage(game.local)}
                                if(game.local!=null) MintButton("只删除 ROM",Modifier.fillMaxWidth(),fill=butter){pop();actions.deleteRom(game.local)}
                            }
                        }
                        if (maxWidth >= 600.dp) {
                            Row(horizontalArrangement=Arrangement.spacedBy(18.dp), verticalAlignment=Alignment.CenterVertically) {
                                CartridgeCover(game.art,Modifier.weight(.42f).clip(square))
                                Box(Modifier.weight(.58f)) { actionsPanel() }
                            }
                        } else Column(verticalArrangement=Arrangement.spacedBy(14.dp)) {
                            CartridgeCover(game.art,Modifier.fillMaxWidth().clip(square))
                            actionsPanel()
                        }
                    }
                    val picks=entries.filter { it.system=="GBA" && it.title!=game.title }.take(6)
                    Picks("猜你喜欢",picks){push(it.id)}
                    Picks("热门游戏",entries.filterNot { it in picks || it.title==game.title }.sortedByDescending { it.downloads }.take(6)){push(it.id)}
                }
                else -> GameDetailPage(mintText("游戏详情"),::pop,{}) { Label(if(pending || entries.isEmpty()) "加载中…" else "没有找到匹配的游戏。") }
            }
        }
    }
    if(core)CoreChooser{core=false}
}
