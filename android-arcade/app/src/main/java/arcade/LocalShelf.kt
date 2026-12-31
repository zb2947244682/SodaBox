package com.jdjy.arcade

import com.jdjy.theme.themeBackground

import com.jdjy.controller.tvInput

import android.content.Intent
import android.provider.DocumentsContract
import com.jdjy.download.gameSources
import com.jdjy.download.originKey
import android.net.Uri
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.*
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.grid.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.*
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.jdjy.rapidgba.*
import kotlinx.coroutines.*

internal class ImportFailure(val reason: String) : Exception(reason)

@Composable
internal fun LocalShelf(platform: LocalPlatform, incoming: Uri?, consume: () -> Unit) {
    val context = LocalContext.current
    val tv = (context as HomeActivity).television
    val prefs = remember { context.shelf(platform.id) }
    val options = LocalDeckOptions.current
    val scope = rememberCoroutineScope()
    var manage by remember { mutableStateOf(false) }
    if(manage) CoreManager(platform.id) { manage=false }
    var plugin by remember { mutableStateOf(CorePlugin.installed(context,platform.id)) }
    androidx.lifecycle.compose.LifecycleResumeEffect(platform.id) {
        plugin=CorePlugin.installed(context,platform.id)
        onPauseOrDispose {}
    }
    var tree by remember { mutableStateOf(prefs.getString("tree",null)?.let(Uri::parse)) }
    var deleting by remember(tree,platform.id) { mutableStateOf<GameFile?>(null) }
    var games by remember { mutableStateOf(emptyList<GameFile>()) }
    var last by remember { mutableStateOf(prefs.getString("last",null)) }
    var message by remember { mutableStateOf("") }
    var query by rememberSaveable { mutableStateOf("") }
    var choosing by remember { mutableStateOf(false) }
    var busy by remember { mutableStateOf(false) }
    var refresh by remember { mutableIntStateOf(0) }
    var conflict by remember { mutableStateOf<Pair<String,CompletableDeferred<Boolean>>?>(null) }
    val layout = rememberCardLayout()
    val grid = rememberLazyGridState()
    val folderPicker = rememberLauncherForActivityResult(OpenDocumentTree()) { uri ->
        if (uri != null) {
            if (folderInUse(context,platform.id,uri)) message = "请选择独立目录，避免同名游戏的存档冲突"
            else try {
                context.contentResolver.takePersistableUriPermission(uri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
                prefs.edit().putString("tree",uri.toString()).apply()
                tree = uri
                message = ""
                refresh++
            } catch (_: SecurityException) { message = "请授予目录读写权限" }
        }
    }
    fun importGame(source: Uri) {
        val target = tree ?: return
        if (busy) return
        busy = true
        scope.launch {
            try {
                withContext(Dispatchers.IO) {
                    platform.importFile(context,target,source) { name ->
                        val answer = CompletableDeferred<Boolean>()
                        withContext(Dispatchers.Main) { conflict = name to answer }
                        answer.await()
                    }
                }
                message = "导入完成"
                query = ""
                refresh++
            } catch (cancel: CancellationException) { throw cancel }
            catch (error: ImportFailure) { message = error.reason }
            catch (_: Exception) { message = "未导入，请检查文件格式、同名文件和目录权限" }
            finally { busy = false; conflict = null }
        }
    }
    var scanning by remember { mutableStateOf(false) }
    if(scanning) tree?.let { folder ->
        com.jdjy.scan.GameScanDialog(folder,platform) {
            scanning=false
            refresh++
        }
    }
    val picker = rememberLauncherForActivityResult(OpenDocument()) { it?.let(::importGame) }
    LaunchedEffect(tree,refresh) {
        val folder = tree ?: return@LaunchedEffect
        games = emptyList()
        try {
            games = withContext(Dispatchers.IO) { platform.scan(context,folder) }
        } catch (cancel: CancellationException) { throw cancel }
        catch (_: Exception) { message = "无法读取目录，请重新授权" }
    }
    val shown = remember(games,query,last) {
        games.filter { it.name.contains(query.trim(),true) }.sortedByDescending { it.uri.toString() == last }
    }
    LaunchedEffect(query,last) { grid.scrollToItem(0) }
    if (choosing) PlatformPicker(platform) { choosing=false }
    BackHandler(busy) { conflict?.second?.complete(false) }
    Column(Modifier.fillMaxSize().themeBackground().safeDrawingPadding().imePadding()
        .padding(if(tv) 28.dp else 14.dp),verticalArrangement=Arrangement.spacedBy(12.dp)) {
        Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(10.dp)) {
            MintIcon("pet",side=30)
            Column(Modifier.weight(1f)) {
                PixelText(platform.title,20,strong=true)
                PixelText(platform.core+" · "+platform.formats,13,sub,lines=2)
            }
            MintButton(platform.id.uppercase()+" ▾") { if(!busy) choosing=true }
        }
        LazyVerticalGrid(if(layout.single) GridCells.Fixed(1) else GridCells.Adaptive(com.jdjy.rapidgba.cardMinimum(tv)),state=grid,
            horizontalArrangement=Arrangement.spacedBy(12.dp),verticalArrangement=Arrangement.spacedBy(12.dp)) {
            item(span={ GridItemSpan(maxLineSpan) }) {
                Column(verticalArrangement=Arrangement.spacedBy(9.dp)) {
                    if(plugin==null) {
                        Column(Modifier.fillMaxWidth().plate(panel).padding(12.dp),verticalArrangement=Arrangement.spacedBy(6.dp)) {
                            Label(platform.id.uppercase()+" · "+mintText("未安装核心"),16,ink,true)
                            Label("请安装对应的核心 APK，返回后自动识别。游戏和存档不会随核心卸载。",14,sub)
                            PixelText("汽水游戏厅-"+platform.id.uppercase()+"核心.apk",14,accent,literal=true)
                            MintButton("核心管理",fill=mint) { manage=true }
                        }
                    } else PixelText(platform.core+" · "+(if(platform.id in CorePlugin.optional) "v"+plugin?.version else mintText("内置")),13,accent)
                    if(platform==PS3) Label("实验性支持，需要 Vulkan。请在 PS3 目录放入官方 PS3UPDAT.PUP，首次加载可能需要数分钟。",14,sub)
                    if(platform==PSX) Label("多轨游戏请将 CUE 和所有 BIN 放在同一目录，再打开 CUE。",14,sub)
                    val folder = tree
                    Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                        MintButton(if(folder==null) "选择游戏目录" else "更换目录",Modifier.weight(1f),"lib",if(folder==null) mint else panel) {
                            if(!busy) try { folderPicker.launch(folder?.takeUnless { context.managed(it) }) }
                            catch (_: android.content.ActivityNotFoundException) { message="系统文件选择器不可用" }
                        }
                        if(folder!=null) MintButton("导入",Modifier.weight(1f),"plus",mint) {
                            if(!busy) try { picker.launch(arrayOf("*/*")) }
                            catch (_: android.content.ActivityNotFoundException) { message="系统文件选择器不可用" }
                        }
                        MintButton("全局遮罩") { if(!busy) options.show(true) }
                    }
                    if(folder!=null) {
                        Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                            Box(Modifier.weight(1f)) {
                                com.zui.compose.ZuiInput(query,{query=it},Modifier.fillMaxWidth(),placeholder=mintText("搜游戏"))
                            }
                            LayoutButton(layout)
                            MintButton("扫描游戏",icon="find") { if (!busy) { message=""; refresh++; scanning=true } }
                        }
                    }
                    if(folder!=null && context.managed(folder)) {
                        val path=remember(folder) { runCatching { context.platformRoot(platform.id).path }.getOrDefault("") }
                        PixelText(path,13,sub,lines=2)
                    }
                    if(folder!=null && platform is DiscPlatform && !context.managed(folder))
                        PixelText("此目录的镜像需要临时复制到应用缓存，请预留空间。",14,sub,lines=3)
                    if(busy) PixelText("正在处理文件…")
                    else if(message.isNotEmpty()) PixelText(message,14,accent,lines=3)
                    else if(folder==null) PixelText("选择独立的游戏目录，已有游戏和存档可直接使用。",15,sub,lines=3)
                    else if(shown.isEmpty()) PixelText("没有找到匹配的游戏。",15,sub)
                    if(incoming!=null && !busy) {
                        Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                            if(folder!=null) MintButton("导入所选文件",fill=butter){ importGame(incoming); consume() }
                            MintButton("取消打开"){ consume() }
                        }
                    }
                }
            }
            items(shown,key={it.uri.toString()}) { game ->
                val title = game.name.substringBeforeLast('.')
                var focused by remember { mutableStateOf(false) }
                GameCardFrame(Modifier.onFocusChanged { focused=it.isFocused }.mintClick(if(focused) butter else panel) {
                    if(!busy && CorePlugin.installed(context,platform.id)==null) {
                        plugin=null
                        scope.launch { grid.scrollToItem(0) }
                    } else if(!busy) {
                        last=game.uri.toString()
                        prefs.edit().putString("last",last).apply()
                        context.startActivity(platform.launch(context,requireNotNull(tree),game).tvInput(context,tv))
                    }
                }, platform.id.uppercase(),layout.single,{
                    CartridgeCover(remember(game.name){mintCover(game.name,title)},Modifier.fillMaxWidth())
                }) {
                    Row(verticalAlignment=Alignment.CenterVertically) {
                        Box(Modifier.weight(1f)) {
                            CardTag(if(context.gameSources().contains(originKey(platform.id.uppercase(),tree,game.name))) "已下载" else "本地导入")
                        }
                        MintButton("删除") { if(!busy) deleting=game }
                    }
                    PixelText(title,16,if(focused) deep else ink,Modifier,true,2,true)
                    Row(verticalAlignment=Alignment.CenterVertically) {
                        PixelText(if(plugin==null) "未安装核心" else if(game.uri.toString()==last)"继续游戏" else "启动",14,if(focused) deep else accent,
                            Modifier.weight(1f))
                        if (!tv && platform is DiscPlatform && plugin!=null)
                            MintButton("串流") {
                                if (!busy) context.startActivity(platform.launch(context,requireNotNull(tree),game)
                                    .putExtra("stream",true))
                            }
                    }
                }
            }
        }
    }
    deleting?.let { game ->
        ConsoleDialog({deleting=null}) {
            ConsolePanel {
                Label("确认删除 ROM",18,ink,true)
                Label(game.name,16,ink,true,literal=true)
                Label("仅删除游戏文件，保留存档、录像、截图和 ZIP",14,sub)
                Label("无法撤销",14,ink,true)
                MintButton("取消"){deleting=null}
                MintButton("只删除 ROM",fill=butter) {
                    val folder=tree
                    deleting=null
                    if(!busy && folder!=null) {
                        busy=true
                        scope.launch {
                            try {
                                withContext(Dispatchers.IO) {
                                    check(platform.scan(context,folder).any { it==game })
                                    check(DocumentsContract.deleteDocument(context.contentResolver,game.uri))
                                }
                                context.gameSources().edit().remove(originKey(platform.id.uppercase(),folder,game.name)).apply()
                                if(last==game.uri.toString()) {
                                    last=null
                                    prefs.edit().remove("last").apply()
                                }
                                games=games.filterNot { it.uri==game.uri }
                                message="已删除 ROM，保留游戏数据。"
                            } catch(e:CancellationException) { throw e }
                            catch(_:Exception) { message="删除失败，请检查文件和目录权限" }
                            finally { busy=false;refresh++ }
                        }
                    }
                }
            }
        }
    }
    conflict?.let { (name,answer) ->
        ConsoleDialog({answer.complete(false)}) {
            ConsolePanel {
                Label(name,16,ink,true,literal=true)
                Label("已有同名数据，确认覆盖？")
                MintButton("取消"){answer.complete(false)}
                MintButton("覆盖",fill=butter){answer.complete(true)}
            }
        }
    }
}
