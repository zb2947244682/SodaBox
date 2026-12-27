package com.jdjy.rapidgba

import com.jdjy.theme.themeBackground
import com.jdjy.theme.focusDetail

import com.jdjy.controller.padNavigation
import com.jdjy.controller.PAD_NAV

import com.jdjy.stream.receiveGame

import com.jdjy.download.gameAlias
import androidx.compose.runtime.saveable.rememberSaveable
import android.Manifest
import android.content.pm.PackageManager
import android.net.Uri
import com.jdjy.scan.GameScanDialog
import android.os.Build
import android.provider.DocumentsContract
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.RequestPermission
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.*
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.*

@Composable
internal fun TvButton(title: String, first: Boolean = false, manage: (() -> Unit)? = null, art: Int? = null, click: () -> Unit) {
    val focus = remember { FocusRequester() }
    var active by remember { mutableStateOf(false) }
    val shape = square
    Box(Modifier.fillMaxWidth().focusRequester(focus).onFocusChanged { active = it.isFocused }
        .plate(if (active) palette.primary else panel)
        .border(palette.ring.dp, if (active) palette.focus else Color.Transparent, shape)
        .focusDetail(palette,active)
        .then(if (manage == null) Modifier.clickable(onClick = click)
            else Modifier.combinedClickable(onClick = click, onLongClick = manage))
        .heightIn(min = 46.dp).padding(start=12.dp,top=10.dp,end=if(palette.pixel)12.dp else 26.dp,bottom=10.dp), contentAlignment = Alignment.CenterStart) {
        val tint = if (active) palette.onPrimary else ink
        if (art == null) Row(verticalAlignment=Alignment.CenterVertically) {
            val device=if(manage==null) com.jdjy.arcade.platforms.firstOrNull { it.title==title } else null
            if(manage==null && (com.jdjy.theme.Art(device?.id.orEmpty(),Modifier.size(34.dp,26.dp)) ||
                    com.jdjy.theme.ActionMark(title,26,"badge"))) Spacer(Modifier.width(8.dp))
            if(manage!=null || !com.jdjy.theme.WordArt(title,25)) Label(title, 16, tint, true, literal = manage != null)
        }
        else Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            CartridgeCover(art, Modifier.fillMaxWidth())
            PixelText(title,16,tint,strong=true,literal=true)
        }
    }
    val mode = androidx.compose.ui.platform.LocalInputModeManager.current
    LaunchedEffect(first) {
        if (first) {
            mode.requestInputMode(androidx.compose.ui.input.InputMode.Keyboard)
            focus.requestFocus()
        }
    }
}

@Composable
internal fun TvSendPicker(games: List<Cartridge>, cancel: () -> Unit, send: (SendRequest) -> Unit) {
    val ctx = LocalContext.current
    var warning by remember { mutableStateOf("") }
    val picker = rememberLauncherForActivityResult(androidx.activity.result.contract.ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            val name = runCatching {
                ctx.contentResolver.query(uri, arrayOf("_display_name"), null, null, null)?.use {
                    if (it.moveToFirst()) it.getString(0) else null
                }
            }.getOrNull()
            if (name == null || !name.endsWith(".apk", true)) warning = "请选择完整的 .apk 文件"
            else send(SendRequest(SendKind.APP, Cartridge(uri, name, -1)))
        }
    }
    var selected by remember { mutableStateOf<Cartridge?>(null) }
    ConsoleDialog(onDismissRequest = cancel, scrollContent = false) {
        ConsolePanel {
            Label("发送到电视", 20, ink, true)
            val game = selected
            if (game == null) {
                if (warning.isNotEmpty()) Label(warning, 14, accent)
                LazyColumn(Modifier.weight(1f, false), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    item { TvButton("发送当前模拟器 APK") { send(SendRequest(SendKind.APP)) } }
                    item { TvButton("选择其他 APK 文件") {
                        runCatching { picker.launch(arrayOf("*/*")) }.onFailure { warning = "系统文件选择器不可用" }
                    } }
                    if (games.isEmpty()) item { Label("添加游戏后也可发送 ROM 和存档。") }
                    items(games) { entry -> TvButton(entry.name) { selected = entry } }
                }
            } else {
                Label(game.name, 16, accent)
                for (kind in listOf(SendKind.ROM, SendKind.BOTH, SendKind.SAVES))
                    TvButton(kind.label) { send(SendRequest(kind, game)) }
            }
            TvButton("取消", click = cancel)
        }
    }
}

@Composable
internal fun TvPause(filter:Int, chooseFilter:(Int)->Unit, immersive: Boolean, slot: Int, mapping: () -> Unit, change: (Int) -> Unit, toggle: () -> Unit, run: (Int) -> Unit) {
    var picking by remember { mutableStateOf(false) }
    if (picking) com.jdjy.stream.FilterPicker(filter,{picking=false},chooseFilter)
    Box(Modifier.fillMaxSize().background(palette.canvas.copy(.96f)), contentAlignment = Alignment.Center) {
        Column(Modifier.width(380.dp).verticalScroll(rememberScrollState()).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(7.dp)) {
            Label("游戏暂停", 22, ink, true)
            TvButton("继续游戏", true) { run(0) }
            TvButton("滤镜 · " + com.jdjy.feedback.DisplayFilters.names[filter]) { picking=true }
            TvButton(if (immersive) "显示掌机外壳" else "进入沉浸模式", click = toggle)
            TvButton("存档槽位    $slot / ${com.jdjy.feedback.SLOT_COUNT}   ›") { change(com.jdjy.feedback.nextSlot(slot)) }
            TvButton("快速保存到槽位 $slot") { run(1) }
            TvButton("读取槽位 $slot") { run(2) }
            TvButton("返回游戏库") { run(7) }
            TvButton("手柄映射",click=mapping)
            Label("游戏请使用手柄，遥控器仅操作菜单", 14, ink)
        }
    }
}

internal data class TvGames(
    val received: List<Cartridge>,
    val local: List<Cartridge>,
    val receiveError: Boolean,
    val localError: Boolean,
) {
    val count get() = received.size + local.size
}

// Keep both document URIs when two games have the same name. Each save stays beside its ROM.
internal fun tvGames(tv: Uri, local: Uri?, scan: (Uri) -> List<Cartridge>): TvGames {
    fun read(tree: Uri) = try { scan(tree) }
        catch (e: CancellationException) { throw e }
        catch (_: Exception) { null }
    val received = read(tv)
    val shared = if (local == null || local == tv) emptyList() else read(local)
    val known = received.orEmpty().mapTo(hashSetOf()) { it.uri }
    return TvGames(received.orEmpty(), shared.orEmpty().filterNot { it.uri in known },
        received == null, shared == null)
}

@Composable
private fun TvGameRow(files: List<Cartridge>, columns: Int, first: Boolean,
                      launch: (Cartridge) -> Unit, manage: (Cartridge) -> Unit) {
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        files.forEachIndexed { index, file ->
            val title = gameAlias(file.uri.toString(), gameBase(file.name))
            val art = remember(file.name, title) { mintCover(file.name, title) }
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                TvButton(title, first && index == 0, { manage(file) }, art) { launch(file) }
                TvButton("管理") { manage(file) }
            }
        }
        repeat(columns - files.size) { Spacer(Modifier.weight(1f)) }
    }
}

@Composable
internal fun TvLibrary(message: String, exit: () -> Unit, play: (Uri) -> Unit) {
    val ctx = LocalContext.current
    val home = androidx.activity.compose.LocalActivity.current as HomeActivity
    DisposableEffect(home) {
        val flag = android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
        home.window.addFlags(flag)
        onDispose { home.window.clearFlags(flag) }
    }
    val version = remember { ctx.packageManager.getPackageInfo(ctx.packageName, 0).versionName }
    val legacyTree = remember { DocumentsContract.buildTreeDocumentUri(ctx.packageName + ".tv", "games") }
    val tree = remember {
        ctx.getSharedPreferences("library",0).getString("tree",null)?.let(Uri::parse)
            ?.takeIf { it.authority == ctx.packageName+".arcade" } ?: legacyTree
    }
    var library by remember { mutableStateOf<TvGames?>(null) }
    var revision by remember { mutableIntStateOf(0) }
    var notice by remember { mutableStateOf(message) }
    var game by remember { mutableStateOf<Cartridge?>(null) }
    val importScope = rememberCoroutineScope()
    var importing by remember { mutableStateOf(false) }
    var scanning by rememberSaveable { mutableStateOf(false) }
    if (scanning) GameScanDialog(tree) {
        scanning = false
        revision++
    }
    var localFile by remember { mutableStateOf<Uri?>(null) }
    val pickFile = rememberLauncherForActivityResult(androidx.activity.result.contract.ActivityResultContracts.OpenDocument()) {
        localFile = it
    }
    val pickState = rememberSavPicker({ notice = "系统文件选择器不可用" }) { target, uri ->
        importing = true
        importScope.launch {
            try {
                notice = withContext(Dispatchers.IO) { importLibraryStates(ctx, target, uri) }
            } catch (e: CancellationException) { throw e }
            catch (e: ReceiveFailure) { notice = e.reason }
            catch (_: Exception) { notice = "导入失败，请选择单个 STATE 或含即时档的 ZIP" }
            finally { importing = false }
        }
    }
    val pickSav = rememberSavPicker({ notice = "系统文件选择器不可用" }) { target, uri ->
        importing = true
        importScope.launch {
            try {
                notice = withContext(Dispatchers.IO) { importLibrarySav(ctx, target, uri) }
            } catch (e: CancellationException) { throw e }
            catch (_: Exception) { notice = "导入 SAV 失败，请检查文件、游戏目录权限和剩余空间。" }
            finally { importing = false }
        }
    }
    fun shareSave(target: Cartridge, states: Boolean) {
        importing = true
        importScope.launch {
            try {
                val chooser = withContext(Dispatchers.IO) { shareLibrarySave(ctx, target, states) }
                ctx.startActivity(chooser)
            } catch (e: CancellationException) { throw e }
            catch (e: ReceiveFailure) { notice = e.reason }
            catch (_: Exception) { notice = "分享失败，请检查目录权限和可用空间" }
            finally { importing = false }
        }
    }
    var receiving by remember { mutableStateOf(false) }
    var outgoing by remember { mutableStateOf<SendRequest?>(null) }
    var pending by remember { mutableStateOf<SendRequest?>(null) }
    var deleting by remember { mutableStateOf(false) }
    val permission = rememberLauncherForActivityResult(RequestPermission()) { allowed ->
        if (!allowed) notice = "传输需要局域网权限，请在系统设置中允许。"
        else if (pending == null) receiving = true else outgoing = pending
        pending = null
    }
    fun transfer(send: SendRequest? = null) {
        if (Build.VERSION.SDK_INT >= 37 &&
            ctx.checkSelfPermission(Manifest.permission.ACCESS_LOCAL_NETWORK) != PackageManager.PERMISSION_GRANTED) {
            pending = send
            permission.launch(Manifest.permission.ACCESS_LOCAL_NETWORK)
        } else if (send == null) receiving = true else outgoing = send
    }
    LaunchedEffect(revision) {
        library = withContext(Dispatchers.IO) {
            val local = ctx.getSharedPreferences("library", 0).getString("tree", null)?.let(Uri::parse)
            tvGames(legacyTree, local) { scanFolder(ctx.contentResolver, it) }
        }
    }
    fun launchGame(file: Cartridge) {
        if (file.bytes == -1L || supportedRomSize(file.bytes)) play(file.uri)
        else notice = "支持常规 GBA 和 64 MiB 扩容卡带"
    }
    BackHandler {
        when {
            localFile != null -> localFile = null
            receiving -> receiving = false
            deleting -> deleting = false
            game != null -> game = null
            else -> exit()
        }
    }
    val screen = androidx.compose.ui.platform.LocalConfiguration.current
    val marginX = (screen.screenWidthDp * .035f).dp
    val marginY = (screen.screenHeightDp * .035f).dp
    Row(Modifier.fillMaxSize().themeBackground().safeDrawingPadding().padding(marginX, marginY),
        horizontalArrangement = Arrangement.spacedBy(marginX.coerceAtMost(28.dp)), verticalAlignment = Alignment.CenterVertically) {
        if (importing) {
            Label("正在处理文件…")
        } else if (localFile != null) {
            Column {
                Label("按文件名导入到电视游戏库，覆盖同名文件。", 16, ink)
                TvButton("取消", true) { localFile = null }
                TvButton("确认导入") {
                    val source = requireNotNull(localFile)
                    localFile = null
                    importing = true
                    importScope.launch {
                        try {
                            notice = withContext(Dispatchers.IO) {
                                importLibraryFile(ctx, tree, source, { true }, { false })
                            }
                            revision++
                        } catch (e: CancellationException) { throw e }
                        catch (_: Exception) { notice = "无法导入，请检查文件、目录权限和剩余空间。" }
                        finally { importing = false }
                    }
                }
            }
        } else if (receiving) {
            TvReceive(tree) { receiving = false; notice = it; revision++ }
        } else {
            val catalog = library
            val selected = game
            val scope = rememberCoroutineScope()
            Column(Modifier.weight(if (screen.screenWidthDp >= 1100) 1.5f else 2f).verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                    if(!com.jdjy.theme.hasWordArt("汽水游戏厅")) MintIcon("pet",side=32)
                    if(!com.jdjy.theme.WordArt("汽水游戏厅",37)) Label("汽水游戏厅",23,ink,true)
                }
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                    val art = selected?.let { mintCover(it.name, gameAlias(it.uri.toString(), gameBase(it.name))) } ?: 0
                    CartridgeCover(art, Modifier.fillMaxWidth(.4f).plate())
                    Column(Modifier.weight(1f)) {
                        Label("电视游戏库", 18, ink, true)
                        if (catalog != null) Label("${catalog.count} 款   ·   v$version", 15, accent)
                    }
                }
                if (notice.isNotEmpty()) Label(notice, 15, accent)
                if (catalog?.receiveError == true) Label("无法读取电视游戏目录，请检查可用空间。", 14, palette.danger)
                if (catalog?.localError == true) Label("无法读取已授权目录，请在手机模式重新授权。", 14, palette.danger)
                if (selected == null) {
                    val switch = com.jdjy.arcade.LocalSelectPlatform.current
                    val chooseRoot = com.jdjy.arcade.LocalRootPicker.current
                    TvButton("接收串流",catalog?.count == 0) { ctx.receiveGame(true) }
                    TvButton("游戏根目录") { chooseRoot() }
                    for(platform in com.jdjy.arcade.platforms.filterIsInstance<com.jdjy.arcade.LocalPlatform>()) {
                        val reason = platform.unavailable()
                        if(reason == null) TvButton(platform.title) { switch(platform) }
                        else Label(platform.title+" · "+reason,14,sub)
                    }
                    TvButton("扫码接收游戏、存档或 APK") { transfer() }
                    TvButton("导入游戏与存档") {
                        try { pickFile.launch(arrayOf("*/*")) }
                        catch (_: android.content.ActivityNotFoundException) { notice = "系统文件选择器不可用" }
                    }
                    TvButton("扫描游戏") { scanning = true }
                    val overlay=LocalDeckOptions.current.overlay
                    val modes=com.jdjy.overlay.Mask.entries.filter { it!=com.jdjy.overlay.Mask.CUSTOM || overlay.installed }
                    TvButton(mintText("全局遮罩")+" · "+mintText(overlay.mode.title)) {
                        overlay.change(modes[(modes.indexOf(overlay.mode)+1)%modes.size])
                    }
                    var allowPad by remember { mutableStateOf(home.padNavigation()) }
                    TvButton(if(allowPad) "允许手柄控制游戏厅 · 开" else "允许手柄控制游戏厅 · 关") {
                        allowPad = !allowPad
                        home.getSharedPreferences("library",0).edit().putBoolean(PAD_NAV,allowPad).apply()
                    }
                    IdentitySelector(tv=true)
                    TvButton("刷新") { notice = ""; revision++ }
                    val mode = LocalAppearance.current
                    val change = LocalSetAppearance.current
                    TvButton(com.jdjy.feedback.uiText("深色模式") + " · " + com.jdjy.feedback.uiText(mode.title)) {
                        change(Appearance.entries[(mode.ordinal + 1) % Appearance.entries.size])
                    }
                    if (!home.nativeTv) TvButton("切回手机模式") { home.useTv(false) }
                } else {
                    Label(selected.name, 16, ink, true, literal = true)
                    Label(if (catalog?.received?.contains(selected) == true) "电视接收目录" else "已授权游戏目录", 14, sub)
                }
            }
            key(selected, deleting) {
                val columns = when {
                    screen.screenWidthDp >= 1600 -> 4
                    screen.screenWidthDp >= 1080 -> 3
                    screen.screenWidthDp >= 760 -> 2
                    else -> 1
                }
                LazyColumn(Modifier.weight(3f).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    if (selected == null) {
                        if (catalog == null) item { Label("正在读取游戏目录…") }
                        else if (catalog.count == 0) {
                            item { ConsolePanel {
                                Label(if (catalog.receiveError || catalog.localError) "暂无可用游戏" else "电视游戏库为空", 20, ink, true)
                                Label("手机和电视连接同一局域网，在电视上选择「扫码接收游戏、存档或 APK」。", 15, sub)
                                Label("手机打开本应用的「设置 → 扫码接收数据」，扫描电视二维码，选择游戏发送。", 15, sub)
                            } }
                        } else {
                            item { Label("按确定启动游戏，长按或选择「管理」操作存档。", 14, sub) }
                            for ((label, files) in listOf("已授权游戏目录" to catalog.local, "电视接收目录" to catalog.received)) {
                                if (files.isEmpty()) continue
                                item { Label(label, 15, accent, true) }
                                items(files.chunked(columns), key = { it.first().uri.toString() }) { row ->
                                    TvGameRow(row, columns, row.first() == (catalog.local.firstOrNull() ?: catalog.received.first()),
                                        { launchGame(it) }, { game = it })
                                }
                            }
                            if (catalog.received.isNotEmpty()) item {
                                Label("游戏与存档保存在应用内，卸载前请先发送到手机。", 14, sub)
                            }
                        }
                    } else if (deleting) {
                        item { Label("删除 ${selected.name} 的 ROM？保留存档。") }
                        item { TvButton("取消", true) { deleting = false } }
                        item { TvButton("确认删除 ROM") {
                            deleting = false
                            game = null
                            scope.launch {
                                notice = if (withContext(Dispatchers.IO) {
                                    runCatching { DocumentsContract.deleteDocument(ctx.contentResolver, selected.uri) }.getOrDefault(false)
                                }) "已删除 ROM，存档已保留" else "删除失败"
                                revision++
                            }
                        } }
                    } else {
                        item { TvButton("启动 · ${gameBase(selected.name)}", true) { launchGame(selected) } }
                        item { TvButton("导出 ZIP") {
                            importing = true
                            importScope.launch {
                                try {
                                    val chooser = withContext(Dispatchers.IO) { exportLibraryZip(ctx, selected) }
                                    ctx.startActivity(chooser)
                                } catch (e: CancellationException) { throw e }
                                catch (_: Exception) { notice = "无法导出，请检查目录权限和剩余空间。" }
                                finally { importing = false }
                            }
                        } }
                        item { TvButton("分享 SAV") { shareSave(selected, false) } }
                        item { TvButton("分享即时存档") { shareSave(selected, true) } }
                        item { TvButton("导入即时存档") { pickState(selected) } }
                        item { TvButton("导入 SAV 存档") { pickSav(selected) } }
                        item { TvButton("发送存档到手机") { transfer(SendRequest(SendKind.SAVES, selected)) } }
                        item { TvButton("发送游戏和存档") { transfer(SendRequest(SendKind.BOTH, selected)) } }
                        item { TvButton("删除 ROM") { deleting = true } }
                        item { TvButton("返回游戏库") { game = null } }
                    }
                }
            }
        }
    }
    outgoing?.let { request -> SendDialog(request) { outgoing = null; notice = it } }
}

@Composable
private fun RowScope.TvReceive(tree: Uri, finish: (String) -> Unit) {
    val resolver = LocalContext.current.contentResolver
    var listener by remember { mutableStateOf<TvReceiver?>(null) }
    var status by remember { mutableStateOf("正在准备接收码…") }
    var question by remember { mutableStateOf<Pair<String, CompletableDeferred<Boolean>>?>(null) }
    var apk by remember { mutableStateOf<Pair<java.io.File, String>?>(null) }
    var busy by remember { mutableStateOf(false) }
    suspend fun ask(label: String): Boolean = withContext(Dispatchers.Main) {
        val reply = CompletableDeferred<Boolean>()
        question = label to reply
        try { reply.await() } finally { question = null }
    }
    DisposableEffect(Unit) { onDispose { listener?.close() } }
    BackHandler {
        if (apk != null) { apk?.first?.delete(); finish("") }
        else if (!busy) finish("") else question?.second?.complete(false)
    }
    val ctx = LocalContext.current
    LaunchedEffect(Unit) {
        var server: TvReceiver? = null
        try {
            withContext(Dispatchers.IO) { server = TvReceiver(lanIp()) }
            val active = requireNotNull(server)
            listener = active
            status = "手机打开汽水游戏厅，在设置中选择「扫码接收数据」，扫码后选择游戏、存档或 APK。"
            val offer = withContext(Dispatchers.IO) { active.use { it.awaitOffer() } }
            listener = null
            busy = true
            val isApk = offer.startsWith("liteapk://")
            if (!ask(if (isApk) "手机请求发送 APK，允许接收吗？" else "手机请求发送游戏或存档，允许接收吗？")) { finish("已取消接收"); return@LaunchedEffect }
            if (isApk) {
                status = "正在接收 APK…"
                apk = withContext(Dispatchers.IO) { receiveApk(ctx, offer) { status = it } }
                return@LaunchedEffect
            }
            status = "正在接收并校验游戏与存档…"
            val saved = withContext(Dispatchers.IO) {
                receiveRom(resolver, tree, offer, progress = { status = it }, overwrite = { ask("覆盖同名游戏 $it？") },
                    confirmSaves = { ask("覆盖电视上的存档？\n$it") })
            }
            finish("已接收 · $saved")
        } catch (e: CancellationException) { throw e }
        catch (e: ReceiveFailure) { finish(e.reason) }
        catch (_: java.net.SocketTimeoutException) { finish("接收超时，请重新生成接收码。") }
        catch (_: Exception) { finish("传输失败，请检查局域网连接和电视存储空间。") }
        finally { server?.close() }
    }
    listener?.let {
        Image(remember(it) { shareQr(it.code) }, "电视接收码", Modifier.weight(1f).fillMaxHeight(.85f))
    }
    Column(Modifier.weight(1f).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Label("接收游戏、存档与 APK", 22, ink, true)
        apk?.let { (file, info) ->
            TvInstall(file, info, finish)
            return@Column
        }
        val prompt = question
        if (prompt != null) {
            Label(prompt.first, 17, ink)
            TvButton("取消", true) { prompt.second.complete(false) }
            TvButton("确认") { prompt.second.complete(true) }
        } else {
            Label(status, 16, ink)
            if (!busy) {
                Label("接收码 3 分钟有效，请仅在可信局域网使用。", 14, sub)
                TvButton("返回游戏库", true) { finish("") }
            }
        }
    }
}
