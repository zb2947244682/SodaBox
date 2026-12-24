package com.jdjy.litebox

import com.jdjy.transfer.forScan
import com.jdjy.transfer.takeScan
import android.content.Intent
import com.jdjy.download.*
import android.net.Uri
import com.jdjy.scan.StorageWelcome
import com.jdjy.scan.GameScanDialog
import android.os.Bundle
import android.provider.DocumentsContract as Docs
import android.view.KeyEvent
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.*
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts.*
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import androidx.core.view.*
import androidx.lifecycle.*
import androidx.lifecycle.compose.*
import kotlinx.coroutines.*

class NdsActivity : ComponentActivity() {
    internal val updates by lazy { com.jdjy.updates.LatestApk(this) }
    internal var receiveRequest by mutableStateOf<String?>(null)

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        val request = intent.receiveAction() ?: return
        if (!intent.takeScan()) return
        setIntent(intent)
        if (running != null) {
            android.widget.Toast.makeText(this, com.jdjy.feedback.uiText("请先返回游戏库再接收文件"), android.widget.Toast.LENGTH_SHORT).show()
        } else receiveRequest = request
    }

    internal var checkResume=true
    private var running by mutableStateOf<DsSession?>(null)
    private var result by mutableStateOf("")

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (savedInstanceState == null && intent.takeScan()) receiveRequest = intent.receiveAction()
        enableEdgeToEdge(statusBarStyle = androidx.activity.SystemBarStyle.dark(android.graphics.Color.TRANSPARENT))
        WindowCompat.getInsetsController(window, window.decorView).isAppearanceLightNavigationBars = false
        setContent {
            Box(Modifier.fillMaxSize().background(Color(0xff14122c))) {
                val current = running
                if (current != null) DsGame(current)
                else DsLibrary(this@NdsActivity, result) { game ->
                    result = ""
                    checkResume=false
                    running = DsSession(this@NdsActivity, game)
                }
                LaunchedEffect(current) {
                    if (current == null) return@LaunchedEffect
                    val bars = WindowCompat.getInsetsController(window, window.decorView)
                    bars.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                    bars.hide(WindowInsetsCompat.Type.systemBars())
                    window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                    try {
                        dsPrefs.edit().putString("last", current.game.name).apply()
                        current.run()
                        // The core has closed and its final battery write has finished.
                        current.importAfterExit?.let { source ->
                            val dir = Uri.parse(requireNotNull(dsPrefs.getString("tree", null)))
                            withContext(Dispatchers.IO) {
                                importDsFile(dir, source, current.game, "sav")
                            }
                            result = "已导入 SAV，下次启动游戏时读取"
                        }
                    } catch (e: CancellationException) { throw e }
                    catch (e: Exception) {
                        android.util.Log.e("LiteNDS", "Game session", e)
                        result = "运行失败，请检查游戏、存档及第二卡槽的文件和权限。"
                    } finally {
                        running = null
                        window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                        bars.show(WindowInsetsCompat.Type.systemBars())
                    }
                }
            }
        }
    }

    override fun onPause() {
        running?.apply { foreground = false; releaseInput() }
        if(running?.ready==true)dsPrefs.edit().putBoolean("interrupted",true).apply()
        updates.pause()
        super.onPause()
    }

    override fun onResume() {
        super.onResume()
        if(running!=null)dsPrefs.edit().remove("interrupted").apply()
        updates.resume()
        running?.foreground = true
    }

    override fun dispatchKeyEvent(event:KeyEvent):Boolean {
        val s=running
        if(s!=null && s.menu.isEmpty() && s.foreground && event.action!=KeyEvent.ACTION_MULTIPLE &&
            s.controls.input(s,s.controls.profile(event),event.keyCode,event.action==KeyEvent.ACTION_DOWN,event.deviceId)) return true
        return super.dispatchKeyEvent(event)
    }

    override fun onGenericMotionEvent(event:android.view.MotionEvent):Boolean {
        val s=running
        if(s!=null && s.menu.isEmpty() && s.foreground && event.isFromSource(android.view.InputDevice.SOURCE_JOYSTICK)){
            s.controls.motion(s,event)
            return true
        }
        return super.onGenericMotionEvent(event)
    }
    override fun onWindowFocusChanged(hasFocus:Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if(!hasFocus) running?.let { it.controls.clear();it.releaseInput() }
    }
}

private data class DsPlan(val scope: Cartridge?, val type: DsDelete, val files: Set<Cartridge>)

@Composable
private fun DsLibrary(ctx: NdsActivity, result: String, start: (Cartridge) -> Unit) {
    val prefs = ctx.dsPrefs
    val resolver = ctx.contentResolver
    val scope = rememberCoroutineScope()
    var tree by remember { mutableStateOf(prefs.getString("tree", null)?.let(Uri::parse)) }
    var page by rememberSaveable { mutableIntStateOf(0) }
    var games by remember { mutableStateOf(emptyList<Cartridge>()) }
    var selected by remember { mutableStateOf<Cartridge?>(null) }
    var message by remember { mutableStateOf(result) }
    var busy by remember { mutableStateOf("") }
    var auto by remember { mutableStateOf(prefs.getBoolean("auto", true)) }
    var migrate by remember { mutableStateOf<Boolean?>(null) }
    var resume by remember { mutableStateOf(prefs.getBoolean("resume",false)) }
    var autoSave by remember { mutableStateOf(prefs.getBoolean("autoSave",false)) }
    var oneVideo by remember { mutableStateOf(prefs.getBoolean("oneVideo", true)) }
    var refresh by remember { mutableIntStateOf(0) }
    var plan by remember(tree) { mutableStateOf<DsPlan?>(null) }
    var recordings by remember { mutableStateOf<Pair<Cartridge, List<Cartridge>>?>(null) }
    var downloadTarget by rememberSaveable { mutableStateOf<String?>(null) }
    var transfer by remember { mutableStateOf<DsTransfer?>(null) }
    var choosing by remember { mutableStateOf(false) }
    var about by remember { mutableStateOf(false) }
    var slotGame by remember { mutableStateOf<Cartridge?>(null) }
    var selectionName by rememberSaveable { mutableStateOf("") }
    var selectionUri by rememberSaveable { mutableStateOf<Uri?>(null) }
    var scanning by rememberSaveable { mutableStateOf(false) }
    var replace by remember { mutableStateOf<Pair<String, CompletableDeferred<Boolean>>?>(null) }
    suspend fun confirmImport(name: String): Boolean = withContext(Dispatchers.Main.immediate) {
        val reply = CompletableDeferred<Boolean>()
        replace = name to reply
        try { reply.await() } finally { replace = null }
    }
    var pickType by rememberSaveable { mutableStateOf("") }
    val last = prefs.getString("last", null)
    val lifecycle by LocalLifecycleOwner.current.lifecycle.currentStateAsState()
    BackHandler(page != 0) { page = 0 }

    fun perform(label: String, block: suspend () -> String) {
        if (busy.isNotEmpty()) return
        busy = label
        message = ""
        scope.launch {
            try { message = block() }
            catch (e: CancellationException) { throw e }
            catch (e: ReceiveFailure) { message = e.reason }
            catch (e: Exception) {
                android.util.Log.e("LiteNDS", label, e)
                message = if (e.message?.startsWith("ZIP 中") == true) e.message.orEmpty()
                    else "操作失败，请检查文件、目录权限和可用空间。"
            } finally { busy = ""; refresh++ }
        }
    }
    LaunchedEffect(tree, refresh, lifecycle) {
        if (lifecycle != Lifecycle.State.RESUMED) return@LaunchedEffect
        if(ctx.intent.action!=Intent.ACTION_MAIN || ctx.receiveRequest!=null) ctx.checkResume=false
        val dir = tree ?: return@LaunchedEffect
        if (!resolver.hasGameDirectory(dir)) {
            games=emptyList()
            prefs.edit().remove("tree").remove("last").apply()
            tree=null
            message="请在设置中重新授权 NDS 目录。"
            return@LaunchedEffect
        }
        try {
            games = withContext(Dispatchers.IO) { ctx.dsGames(dir) }.sortedByDescending { it.name == last }
            if(ctx.checkResume && result.isEmpty() && resume && prefs.getBoolean("interrupted",false)) {
                ctx.checkResume=false
                prefs.edit().remove("interrupted").apply()
                games.firstOrNull{it.name==last}?.let(start)
            }
            ctx.checkResume=false
        } catch (e: CancellationException) { throw e }
        catch (_: Exception) { games = emptyList(); message = "请在设置中重新授权 NDS 目录。" }
    }
    val picker = rememberLauncherForActivityResult(OpenDocument()) { uri ->
        val dir = tree
        val type = pickType
        val chosen = selectionUri?.let { Cartridge(it, selectionName, 0) }
        selectionUri = null
        selectionName = ""
        pickType = ""
        if (uri != null && dir != null) {
            if (type == "gba" || type == "gbaSave") {
                if (chosen != null) perform("正在连接第二卡槽…") {
                    val name = ctx.displayName(uri)
                    require(name.endsWith(if (type == "gba") ".gba" else ".sav", true))
                    resolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
                    val key = ":" + chosen.stem
                    prefs.edit().apply {
                        if (type == "gba") {
                            remove("gbaSave$key")
                            remove("gbaSaveName$key")
                        }
                        putString(type + key, uri.toString())
                        putString(type + "Name" + key, name)
                    }.apply()
                    slotGame = chosen
                    "第二卡槽已设置"
                }
            } else if (type == "file" || type == "zip" || (type in setOf("state", "sav") && chosen != null)) {
                perform("正在导入…") {
                    val name = withContext(Dispatchers.IO) { ctx.importDsFile(dir, uri, chosen, type, ::confirmImport) }
                    page = 0
                    "已导入 $name"
                }
            }
        }
    }
    var afterAuthorization by rememberSaveable { mutableStateOf("") }
    val folderPicker = rememberLauncherForActivityResult(LocalGameDirectory()) { selected ->
        val pending=afterAuthorization
        afterAuthorization=""
        if (selected != null) scope.launch {
            runCatching {
                val uri=ctx.platformGrant(selected, "nds")
                val previous=tree
                prefs.edit().putString("tree",uri.toString()).apply {
                    if (uri!=previous) remove("last")
                }.apply()
                if (uri!=previous) games=emptyList()
                tree=uri
                refresh++
                message=""
                when(pending) {
                    "download" -> downloadTarget=""
                    "receive" -> transfer=DsTransfer.Receive(false)
                    "file","zip" -> { pickType=pending; picker.launch(arrayOf("*/*")) }
                    else -> page=0
                }
            }.onFailure { message="目录授权失败，请选择手机上的本地目录。" }
        }
    }
    fun choose(pending:String="") {
        afterAuthorization=pending
        val previous=tree?.takeIf {resolver.hasGameDirectory(it)}
        if (previous == null) runCatching {
            java.io.File(android.os.Environment.getExternalStorageDirectory(), "$DEFAULT_GAME_ROOT/NDS").mkdirs()
        }
        runCatching { folderPicker.launch(if (previous == null) gameStart("$DEFAULT_GAME_ROOT/NDS")
            else gameDirectoryStart(DEFAULT_GAME_ROOT, previous)) }
            .onFailure { afterAuthorization=""; message="设备缺少可用的系统文件选择器。" }
    }
    fun openDownload() {
        if(tree==null) choose("download") else downloadTarget=""
    }
    migrate?.let { restore ->
        MigrationDialog(restore,"$GAME_ROOT/NDS",tree?.let { mapOf("" to it) }.orEmpty(),
            blocked={ busy.isNotEmpty() || transfer!=null || NdsDownloadService.queue.status.value.progress.isNotEmpty() },
            activate={dest->check(prefs.edit().putString("tree",dest.toString()).commit())}) { dest ->
                migrate=null
                if(dest!=null){tree=dest;refresh++;message="游戏目录已更新"}
            }
    }
    ctx.PcLink { refresh++ }
    LaunchedEffect(ctx.receiveRequest) {
        if(ctx.receiveRequest!=RECEIVE_ROM_ACTION || !ctx.intent.hasExtra("dataCode"))return@LaunchedEffect
        ctx.receiveRequest = null
        if (busy.isNotEmpty() || transfer != null) {
            message = "请先完成当前操作"
            return@LaunchedEffect
        }
        page = 2
        if (tree?.let { resolver.hasGameDirectory(it) } != true) choose("receive")
        else {
            transfer = DsTransfer.Receive(false, ctx.intent.getStringExtra("dataCode"))
            ctx.intent.removeExtra("dataCode")
        }
    }
    fun pick(type: String, game: Cartridge? = null) {
        if (tree == null) { choose(type); return }
        selected = null
        slotGame = null
        selectionName = game?.name.orEmpty()
        selectionUri = game?.uri
        pickType = type
        picker.launch(arrayOf("*/*"))
    }
    fun confirm(type: DsDelete, game: Cartridge? = null) {
        val dir = tree ?: return choose()
        selected = null
        perform("正在查找文件…") {
            val files = withContext(Dispatchers.IO) { ctx.dsPlan(dir, game, type) }
            if (files.isEmpty()) "没有可清除的文件。" else {
                plan = DsPlan(game, type, files)
                ""
            }
        }
    }
    val lists = listOf(rememberLazyListState(), rememberLazyListState(), rememberLazyListState())
    Box(Modifier.fillMaxSize().background(Brush.linearGradient(listOf(Color(0xff322950), Color(0xff161625), Color(0xff282443))))) {
        Column(Modifier.fillMaxSize().safeDrawingPadding()) {
            LazyColumn(Modifier.fillMaxWidth().weight(1f), state = lists[page],
                contentPadding = PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                if (message.isNotEmpty()) item { Label(message, 14, Color(0xffffdf94)) }
                when (page) {
                    0 -> {
                        if (games.isEmpty()) item {
                            Label(if (tree == null) "请授权内部存储 / EGAME，游戏保存在 EGAME/NDS。"
                                else "还没有游戏。打开「设置 → 扫描游戏」，查找手机里的 NDS 和 ZIP。", 15, sub)
                        }
                        items(games, key = { it.uri.toString() }) { game ->
                            Row(Modifier.fillMaxWidth()
                                .background(Brush.linearGradient(listOf(Color(0xff49437b), Color(0xff242142))), RoundedCornerShape(17.dp))
                                .border(1.dp, Color(0x80bdb6f2), RoundedCornerShape(17.dp))
                                .combinedClickable(onClick = { if (busy.isEmpty()) start(game) },
                                    onLongClickLabel = "管理游戏、存档和录像", onLongClick = { selected = game })
                                .padding(14.dp), verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                                ControllerGlyph()
                                Column(Modifier.weight(1f)) {
                                    Label(gameAlias(game.uri.toString(),game.stem),17,ink,true, literal=true)
                                    val size = if (game.bytes > 0) "%.1f MiB".format(game.bytes / 1048576.0) else "NDS"
                                    val status = if (game.name == last) "上次游戏 · " else ""
                                    val slot = if (prefs.contains("gba:" + game.stem)) " · 第二卡槽" else ""
                                    Label(status + size + slot, 13, sub)
                                }
                                Label("›", 23, Color(0xffffdf94), true)
                            }
                        }
                    }
                    else -> {
                        item { ConsolePanel {
                            SettingRow("从链接下载","支持 NDS、ZIP 下载和本地解压") {
                                openDownload()
                            }
                            Label("局域网传输", 15, accent, true)
                            SettingRow("发送游戏或录像", "选择 ROM、存档或 MP4 生成分享码") {
                                if (games.isEmpty()) message = "请先添加游戏。" else choosing = true
                            }
                            SettingRow(SCAN_DATA, "自动识别安装包、游戏、存档和录像") {
                                ctx.receiveRequest = RECEIVE_APK_ACTION
                            }
                        } }
                        item { ConsolePanel {
                            Label("游戏与存档", 15, accent, true)
                            SettingRow("游戏目录", tree?.let {gameDirectoryLabel("NDS",it)} ?: "默认 /$DEFAULT_GAME_ROOT/NDS，点击授权或更换") { choose() }
                            SettingRow("目录迁移","移动游戏、存档、录像和截图到新目录"){migrate=false}
                            SettingRow("存储路径还原","迁移到内部存储 / EGAME/NDS"){migrate=true}
                            SettingRow("扫描游戏", "查找游戏库外的 NDS 和 ZIP，勾选后入库") { scanning = true }
                            SettingRow("导入游戏与存档", "支持 NDS、SAV、STATE 和 ZIP，单个存档按文件名归档") { pick("file") }
                            SettingRow("自动读取即时存档", "启动时恢复最近的可用槽位", auto) {
                                auto = !auto
                                prefs.edit().putBoolean("auto", auto).apply()
                            }
                            SettingRow("自动保存即时存档","切到后台或退出游戏时保存到独立自动档",autoSave) {
                                autoSave=!autoSave
                                prefs.edit().putBoolean("autoSave",autoSave).apply()
                            }
                            SettingRow("继续上次游戏","上次切到后台后，重新打开时直接启动该游戏",resume){
                                resume=!resume
                                prefs.edit().putBoolean("resume",resume).apply()
                            }
                            SettingRow("同 ROM 只留 1 个视频", "新录像保存成功后清理该游戏的旧录像", oneVideo) {
                                oneVideo = !oneVideo
                                prefs.edit().putBoolean("oneVideo", oneVideo).apply()
                            }
                        } }
                        item { ConsolePanel {
                            Label("批量清理", 15, Color(0xffffb4ab), true)
                            SettingRow("清空全部存档", "清除游戏内存档和全部即时存档") { confirm(DsDelete.SAVE) }
                            SettingRow("清空全部 ROM", "只删除 .nds 文件，保留游戏数据") { confirm(DsDelete.ROM) }
                            SettingRow("清空全部截图", "仅删除 NDS 游戏带时间戳的截图") { confirm(DsDelete.SHOT) }
                            SettingRow("清空全部录像", "删除游戏目录内的所有 NDS 录像") { confirm(DsDelete.MOVIE) }
                        } }
                        item { ConsolePanel {
                            Label("应用分享", 15, accent, true)
                            SettingRow("发送本应用", "扫码分享当前安装的完整 APK") {
                                transfer = DsTransfer.Send(SendRequest(SendKind.APP))
                            }
                        } }
                        item { ConsolePanel {
                            SettingRow("关于", "版本、模拟器核心与使用说明") { about = true }
                        } }
                    }
                }
            }
            Row(Modifier.fillMaxWidth().padding(12.dp).background(Color(0xff161625), RoundedCornerShape(17.dp)).padding(5.dp)) {
                listOf("首页","设置").forEachIndexed { n, title ->
                    val i = n*2
                    Box(Modifier.weight(1f).background(if (page == i) Color(0xff49437b) else Color.Transparent, RoundedCornerShape(14.dp))
                        .clickable(role = Role.Tab) { page = i; message = ""; refresh++ }.height(48.dp),
                        contentAlignment = Alignment.Center) { Label(title, 16, if (page == i) Color(0xffffdf94) else sub, true) }
                }
            }
        }
    }
    StorageWelcome(tree == null, message) { choose() }
    if (scanning) tree?.let { dir ->
        GameScanDialog(dir) { imported ->
            scanning = false
            if (imported) page = 0
            refresh++
        }
    }
    replace?.let { (name, reply) ->
        ConsoleDialog(onDismissRequest = { reply.complete(false) }) {
            ConsolePanel {
                Label(name, 17, ink, true, literal = true)
                Label("游戏库已有同名内容。覆盖会替换同名文件，ZIP 可能包含存档。")
                MenuAction("取消") { reply.complete(false) }
                MenuAction("覆盖") { reply.complete(true) }
            }
        }
    }
    ctx.GameDownloadPanel(NdsDownloadService.queue,NdsDownloadService::class.java,"NDS",tree,
        downloadTarget,{downloadTarget=null}) { text,ok ->
        message=text
        if(ok){refresh++;page=0}
    }
    transfer?.let { task ->
        DsTransfers(task, tree) { text ->
            transfer = null
            message = text
            refresh++
        }
    }
    if (choosing) ConsoleDialog(onDismissRequest = { choosing = false }, scrollContent = false) {
        ConsolePanel {
            Label("选择要发送的游戏",18,ink,true)
            LazyColumn(Modifier.weight(1f,fill=false),verticalArrangement=Arrangement.spacedBy(8.dp)) {
                items(games) { game -> MenuAction(game.name) { choosing = false; selected = game } }
            }
            MenuAction("取消") { choosing = false }
        }
    }
    selected?.let { game ->
        ConsoleDialog(onDismissRequest = { selected = null }) {
            ConsolePanel {
                Label(game.name, 17, ink, true)
                fun shareSave(states: Boolean) {
                    selected = null
                    perform("正在分享存档…") {
                        val chooser = withContext(Dispatchers.IO) { ctx.dsShareSave(game, states) }
                        ctx.startActivity(chooser)
                        ""
                    }
                }
                Label("游戏存档", 14, accent, true)
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    GameAction("分享 SAV") { shareSave(false) }
                    GameAction("分享即时存档") { shareSave(true) }
                }
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    GameAction("导入 SAV 存档") { pick("sav", game) }
                    GameAction("导入即时存档") { pick("state", game) }
                }
                Label("即时档全部打包分享，可导入单个 STATE 或 ZIP。按当前游戏改名并备份原档。", 13, sub)
                MenuAction("第二卡槽 · GBA 联动") { selected = null; slotGame = game }
                if(ctx.gameSources().contains(originKey("NDS",tree,game.name))) {
                    MenuAction("从原始URL更新"){selected=null;downloadTarget=game.name}
                }
                RenameGame("NDS", tree, game.uri.toString(), game.name,
                    action = { label, active, click -> MenuAction(label, active, click) }) {
                    selected = null
                    refresh++
                }
                MenuAction("查看录像") {
                    selected = null
                    perform("正在查找录像…") {
                        recordings = game to withContext(Dispatchers.IO) { ctx.dsFolder(game).movies(game.stem) }
                        ""
                    }
                }
                Label("局域网发送", 14, accent, true)
                for (row in listOf(listOf(SendKind.BOTH,SendKind.VIDEO),listOf(SendKind.ROM,SendKind.SAVES))) {
                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        row.forEach { kind -> GameAction(kind.label) {
                            selected = null
                            transfer = if (kind == SendKind.VIDEO) DsTransfer.Videos(game)
                                else DsTransfer.Send(SendRequest(kind,game))
                        } }
                    }
                }
                Label("对方在「设置 → 扫码接收数据」扫码",13,sub)
                Label("系统分享", 14, accent, true)
                MenuAction("发送 ROM") {
                    selected = null
                    ctx.startActivity(shareFile(game.uri,game.name,"application/octet-stream","发送 ROM"))
                }
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    GameAction("导出 ZIP") {
                        selected = null
                        perform("正在导出 ZIP…") {
                            val intent = withContext(Dispatchers.IO) { ctx.dsZip(game) }
                            ctx.startActivity(intent)
                            "ZIP 已保存到游戏同名文件夹。"
                        }
                    }
                    GameAction("导入 ZIP") { pick("zip") }
                }
                Label("按包内游戏名导入，包含截图和录像。", 13, sub)
                Label("清除数据", 14, Color(0xffffb4ab), true)
                for (type in listOf(DsDelete.SAVE, DsDelete.MOVIE, DsDelete.SHOT)) {
                    Row { GameAction(type.label,true) { confirm(type, game) } }
                }
                Label("删除游戏",14,Color(0xffffb4ab),true)
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    GameAction("只删除 ROM", true) { confirm(DsDelete.ROM,game) }
                    GameAction("全部删除", true) { confirm(DsDelete.ALL,game) }
                }
                MenuAction("取消") { selected = null }
            }
        }
    }
    slotGame?.let { game ->
        val key = ":" + game.stem
        ConsoleDialog(onDismissRequest = { slotGame = null }) {
            ConsolePanel {
                Label("第二卡槽 · GBA 联动",18,ink,true)
                Label(game.stem,15,accent)
                Label("选择对应地区的 GBA 卡带，启动时自动插入。只读取副本，不改写 GBA 文件。更换卡带后旧即时存档需恢复原配置才能读入。",14,sub)
                SettingRow("GBA 卡带", prefs.getString("gbaName$key", null) ?: "选择 .gba 文件") { pick("gba",game) }
                if (prefs.contains("gba$key")) {
                    SettingRow("GBA 存档", prefs.getString("gbaSaveName$key", null) ?: "可选，选择游戏内 .sav 文件") { pick("gbaSave",game) }
                    MenuAction("拔出卡带") {
                        prefs.edit().remove("gba$key").remove("gbaName$key").remove("gbaSave$key").remove("gbaSaveName$key").apply()
                        refresh++
                        slotGame = null
                    }
                }
                MenuAction("完成",true) { slotGame = null }
            }
        }
    }
    recordings?.let { (game, videos) ->
        RecordingBrowser(game, videos, { recordings = null }) { movie ->
            recordings = null
            perform("正在删除录像…") {
                recordings = game to withContext(Dispatchers.IO) {
                    val folder = ctx.dsFolder(game)
                    folder.deleteRecording(movie)
                    folder.movies(game.stem)
                }
                "已删除录像。"
            }
        }
    }
    plan?.let { request ->
        ConsoleDialog(onDismissRequest = { plan = null }) {
            ConsolePanel {
                val target = request.type
                val title = if (request.scope == null) target.bulk else target.label
                Label("确认$title？",18,Color(0xffffb4ab),true)
                request.scope?.let { Label(it.name,15,ink,true) }
                val note = when (target) {
                    DsDelete.ROM -> "只删除游戏文件，保留存档和录像。"
                    DsDelete.ALL -> "游戏、存档、录像、截图和 ZIP 将被删除。"
                    DsDelete.SHOT -> "只删除截图，保留其他文件。"
                    DsDelete.MOVIE -> "仅删除录像。"
                    DsDelete.SAVE -> "将删除游戏内存档和即时存档。"
                }
                Label(note + "共 " + request.files.size + " 个文件。共用目录的应用也会受到影响，无法撤销。",14,sub)
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    GameAction("取消") { plan = null }
                    GameAction("确认删除",true) {
                        plan = null
                        perform("正在删除…") {
                            val dir = requireNotNull(tree)
                            withContext(Dispatchers.IO) {
                                check(ctx.dsPlan(dir,request.scope,target) == request.files)
                                for (item in request.files) check(Docs.deleteDocument(resolver,item.uri))
                            }
                            "已删除 " + request.files.size + " 个文件。"
                        }
                    }
                }
            }
        }
    }
    if (about) ConsoleDialog(onDismissRequest = { about = false }) {
        ConsolePanel {
            val version = ctx.packageManager.getPackageInfo(ctx.packageName,0).versionName
            Label("汽水NDS模拟器 · v$version",19,ink,true)
            Label("制作日期 · "+com.jdjy.flashcast.BuildConfig.MADE_ON, 14, sub)
            Label("melonDS 1.1 · GPL v3\n使用自带的开源启动环境。请仅使用有权使用的游戏副本。",14,sub)
            Label("存档、截图、录像和 ZIP 保存在游戏旁的同名目录。",14,sub)
            MenuAction("下载最新版") { ctx.updates.start() }
            MenuAction("核心源码和许可") {
                ctx.startActivity(Intent(Intent.ACTION_VIEW,Uri.parse("https://github.com/melonDS-emu/melonDS/tree/1.1")))
            }
            MenuAction("关闭",true) { about = false }
        }
    }
    if (busy.isNotEmpty() && replace == null) ConsoleDialog(onDismissRequest = {}) { ConsolePanel { Label(busy,16,ink,true) } }
}
