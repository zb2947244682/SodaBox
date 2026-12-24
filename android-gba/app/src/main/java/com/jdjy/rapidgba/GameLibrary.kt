package com.jdjy.rapidgba

import com.jdjy.transfer.DataKind
import com.jdjy.transfer.dataKind

import androidx.activity.compose.BackHandler
import com.jdjy.download.*
import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import androidx.core.content.ContextCompat
import androidx.activity.result.contract.ActivityResultContracts.RequestPermission
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.semantics.Role
import com.zui.compose.ZuiWrap
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import android.content.ContentResolver
import android.content.Intent
import android.database.Cursor
import android.net.Uri
import com.jdjy.scan.StorageWelcome
import com.jdjy.scan.GameScanDialog
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.compose.foundation.selection.selectable
import androidx.activity.result.contract.ActivityResultContracts.StartActivityForResult
import androidx.compose.foundation.*
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.grid.rememberLazyGridState
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.layout.layout
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.drawscope.*
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.currentStateAsState
import java.util.Locale
import kotlinx.coroutines.*

internal data class Cartridge(val uri: Uri, val name: String, val bytes: Long)

internal val romColumns =
    arrayOf(
        Document.COLUMN_DOCUMENT_ID,
        Document.COLUMN_DISPLAY_NAME,
        Document.COLUMN_MIME_TYPE,
        Document.COLUMN_SIZE,
    )

internal fun readCartridges(tree: Uri, rows: Cursor): List<Cartridge> {
    val id = rows.getColumnIndexOrThrow(Document.COLUMN_DOCUMENT_ID)
    val name = rows.getColumnIndexOrThrow(Document.COLUMN_DISPLAY_NAME)
    val type = rows.getColumnIndexOrThrow(Document.COLUMN_MIME_TYPE)
    val size = rows.getColumnIndex(Document.COLUMN_SIZE)
    val games = mutableListOf<Cartridge>()
    while (rows.moveToNext()) {
        val title = rows.getString(name) ?: continue
        if (!title.endsWith(".gba", true) || rows.getString(type) == Document.MIME_TYPE_DIR)
            continue
        val doc = rows.getString(id) ?: continue
        games +=
            Cartridge(
                DocumentsContract.buildDocumentUriUsingTree(tree, doc),
                title,
                if (size < 0 || rows.isNull(size)) -1 else rows.getLong(size),
            )
    }
    return games.distinctBy { it.uri }.sortedBy { it.name.lowercase(Locale.ROOT) }
}

private const val access = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION

internal fun scanFolder(resolver: ContentResolver, folder: Uri): List<Cartridge> {
    val parent = DocumentsContract.getTreeDocumentId(folder)
    val children = DocumentsContract.buildChildDocumentsUriUsingTree(folder, parent)
    return requireNotNull(resolver.query(children, romColumns, null, null, null)).use {
        readCartridges(folder, it)
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
internal fun GameLibrary(message: String, exit: () -> Unit, incoming: Uri?, consume: () -> Unit, join: (Uri, String) -> Unit, hostGame: (Uri, Int, Boolean) -> Unit, launch: (Uri) -> Unit) {
    val ctx = LocalContext.current
    var support by remember { mutableStateOf(false) }
    if (support) ConsoleDialog({ support = false }) {
        Column {
            ConsolePanel {
                Label("请作者喝杯咖啡", 19, ink, true)
                var wechat by remember { mutableStateOf(false) }
                Label("如果你喜欢这款软件，欢迎请我喝杯咖啡。谢谢你的支持！", 15, accent, true)
                Label(if (wechat) "微信支付" else "支付宝", 16, accent, true)
                androidx.compose.foundation.Image(
                    painter = androidx.compose.ui.res.painterResource(
                        if (wechat) com.jdjy.rapidgba.R.drawable.support_wechat
                        else com.jdjy.rapidgba.R.drawable.support_alipay
                    ),
                    contentDescription = if (wechat) "微信支付收款码" else "支付宝收款码",
                    modifier = Modifier.size(240.dp).align(androidx.compose.ui.Alignment.CenterHorizontally),
                )
                ConsoleAction(if (wechat) "切换到支付宝" else "切换到微信支付") { wechat = !wechat }
                Label("打赏完全自愿，不影响任何功能。可截图后在支付应用中识别，付款前请核对收款人。", 13, sub)
                ConsoleAction("关闭") { support = false }
            }
        }
    }
    var about by remember { mutableStateOf(false) }
    if (about) ConsoleDialog(onDismissRequest = { about = false }) {
        Column {
            ConsolePanel {
                val version = remember {
                    ctx.packageManager.getPackageInfo(ctx.packageName, 0).versionName
                }
                Label("关于汽水GBA模拟器 · v$version", 19, accent, true)
                Label("制作日期 · "+com.jdjy.rapidgba.BuildConfig.MADE_ON, 14, sub)
                Label("支持本地游戏、即时存档、录像和联机。")
                Label("作者    苏打汽水\n邮箱    2947244682@qq.com")
                val updater = (androidx.activity.compose.LocalActivity.current as HomeActivity).updates
                ConsoleAction(updater.caption.value, true) { updater.start() }
                SupportButton { support = true }
                Label("使用声明", 16, accent, true)
                Label("本软件仅供个人使用，禁止商业用途。")
                Label("请仅使用有权使用的 ROM、存档和素材。分享游戏、录像或直播前，请确认已获相应授权。")
                Label("请遵守适用法律法规，使用者应依法承担自身行为产生的责任。", 14, sub)
                ConsoleAction("关闭") { about = false }
            }
        }
    }
    val prefs = remember { ctx.getSharedPreferences("library", 0) }
    val resolver = ctx.contentResolver
    var tree by remember { mutableStateOf(prefs.getString("tree", null)?.let { Uri.parse(it) }) }
    var games by remember(tree) { mutableStateOf(emptyList<Cartridge>()) }
    var error by remember { mutableStateOf("") }
    var pending by remember { mutableStateOf(false) }
    var scanning by rememberSaveable { mutableStateOf(false) }
    var generation by remember { mutableIntStateOf(0) }
    val scope = rememberCoroutineScope()
    var continueOnLaunch by remember { mutableStateOf(prefs.getBoolean(com.jdjy.feedback.CONTINUE_KEY, false)) }
    var saveOnLeave by remember { mutableStateOf(prefs.getBoolean(com.jdjy.feedback.AUTO_SAVE_KEY, false)) }
    var autoRead by remember { mutableStateOf(prefs.getBoolean("autoReadState", true)) }
    var category by remember { mutableIntStateOf(0) }
    var inside by remember { mutableStateOf<LobbyRoom?>(null) }
    var targetPlayer by remember { mutableIntStateOf(0) }
    var lobbyPage by rememberSaveable { mutableStateOf(false) }
    var editLobby by rememberSaveable { mutableStateOf(false) }
    var oneVideo by remember { mutableStateOf(prefs.getBoolean("oneVideo", true)) }
    var url by remember { mutableStateOf(lobbyUrl(ctx)) }
    var rooms by remember { mutableStateOf<List<LobbyRoom>>(emptyList()) }
    var number by remember { mutableStateOf("") }
    var pass by remember { mutableStateOf("") }
    var preferReplay by remember { mutableStateOf(false) }
    var watching by remember { mutableStateOf<Pair<LobbyRoom, String>?>(null) }
    var detail by remember { mutableStateOf<LobbyRoom?>(null) }
    var settingsPage by rememberSaveable { mutableStateOf(false) }
    var manageGames by remember(tree) { mutableStateOf(emptyList<Cartridge>()) }
    var selected by remember(tree) { mutableStateOf<Cartridge?>(null) }
    var receiveAfterPicker by rememberSaveable { mutableStateOf(false) }
    var downloadAfterPicker by rememberSaveable { mutableStateOf(false) }
    var downloadDialog by remember { mutableStateOf(false) }
    var updateName by remember { mutableStateOf<String?>(null) }
    var link by remember { mutableStateOf("") }
    LaunchedEffect(downloadDialog) {
        if (!downloadDialog) updateName = null
        else if (updateName == null) link = initialRomUrl(prefs.getString("lastRomDownloadUrl", null))
    }
    var savePrompt by remember { mutableStateOf<Pair<String, CompletableDeferred<Boolean>>?>(null) }
    suspend fun confirmSaves(name: String): Boolean = withContext(Dispatchers.Main.immediate) {
        val reply = CompletableDeferred<Boolean>()
        savePrompt = name to reply
        try { reply.await() } finally { savePrompt = null }
    }
    var overwritePrompt by remember { mutableStateOf<Pair<String, CompletableDeferred<Boolean>>?>(null) }
    var autoOverwrite by remember { mutableStateOf(prefs.getBoolean("autoOverwrite", false)) }
    fun saveOverwrite(value: Boolean) {
        autoOverwrite = value
        prefs.edit().putBoolean("autoOverwrite", value).apply()
    }
    suspend fun allowOverwrite(name: String): Boolean = withContext(Dispatchers.Main.immediate) {
        if (autoOverwrite) return@withContext true
        val reply = CompletableDeferred<Boolean>()
        overwritePrompt = name to reply
        try { reply.await() } finally { overwritePrompt = null }
    }
    var cleanup by remember(tree) { mutableStateOf<LibraryCleanup?>(null) }
    var storageHelp by remember { mutableStateOf(false) }
    var busy by remember { mutableStateOf("") }
    var notice by remember { mutableStateOf("") }
    BackHandler {
        if (busy.isEmpty()) {
            if (lobbyPage) lobbyPage = false else if (settingsPage) settingsPage = false else exit()
        }
    }
    LaunchedEffect(incoming) { if (incoming != null) { settingsPage = false; lobbyPage = false } }
    fun perform(label: String, block: suspend () -> String) {
        if (busy.isNotEmpty()) return
        busy = label
        notice = ""
        scope.launch {
            try {
                notice = block()
            } catch (e: CancellationException) {
                throw e
            } catch (failure: ReceiveFailure) {
                notice = failure.reason
            } catch (_: RomConflict) {
                notice = "存在同名游戏或文件，已取消接收，原文件已保留。"
            } catch (_: Exception) {
                notice = when {
                    label.contains("大厅") || label.contains("房间") -> "联机服务不可用，请检查大厅地址、网络与证书。"
                    label.contains("分享存档") -> "分享失败，请检查目录权限和可用空间"
                    label.contains("导入即时存档") -> "导入失败，请选择单个 STATE 或含即时档的 ZIP"
                    label.contains("导出 ZIP") -> "无法导出，请检查游戏、存档、目录权限和剩余空间。"
                    label.contains("导入 SAV") -> "导入 SAV 失败，请检查文件、游戏目录权限和剩余空间。"
                    label.contains("导入") -> "无法导入，请检查文件、目录权限和剩余空间。"
                    label.startsWith("正在删除") -> "未能全部删除，请检查目录权限及剩余文件。"
                    label.startsWith("正在查找") -> "无法查找文件，请检查游戏目录权限。"
                    else -> "接收失败，请检查同一局域网、二维码有效期和目录权限。"
                }
            } finally {
                busy = ""
                generation++
            }
        }
    }
    fun granted(permission: String) =
        ContextCompat.checkSelfPermission(ctx, permission) == PackageManager.PERMISSION_GRANTED
    fun networkAllowed() = Build.VERSION.SDK_INT < 37 || granted(Manifest.permission.ACCESS_LOCAL_NETWORK)
    var denied by rememberSaveable { mutableStateOf("") }
    var roomScan by rememberSaveable { mutableStateOf(false) }
    var invitation by remember { mutableStateOf<Pair<RoomInvite, Cartridge?>?>(null) }
    var apkCode by remember { mutableStateOf<String?>(null) }
    var sending by remember { mutableStateOf<SendRequest?>(null) }
    var awaitingAccess by remember { mutableStateOf<SendRequest?>(null) }
    var recordings by remember(tree) { mutableStateOf<Pair<Cartridge, List<Cartridge>>?>(null) }
    var videosToSend by remember { mutableStateOf(emptyList<Cartridge>()) }
    var fileCode by remember { mutableStateOf<String?>(null) }
    val sendPermission = rememberLauncherForActivityResult(RequestPermission()) { allowed ->
        if (allowed && networkAllowed()) sending = awaitingAccess else notice = "请允许局域网访问后重试。"
        awaitingAccess = null
    }
    fun send(request: SendRequest) {
        selected = null
        videosToSend = emptyList()
        if (Build.VERSION.SDK_INT >= 37 && !networkAllowed()) {
            awaitingAccess = request
            sendPermission.launch(Manifest.permission.ACCESS_LOCAL_NETWORK)
        } else sending = request
    }
    var hosting by remember { mutableStateOf<Int?>(null) }
    var directEntry by remember { mutableStateOf(false) }
    fun chooseGame(kind: Int) {
        val folder = tree
        if (folder == null) {
            lobbyPage = false
            settingsPage = true
            notice = "请先选择游戏目录，再回大厅选择游戏。"
            return
        }
        perform("正在查找游戏…") {
            games = withContext(Dispatchers.IO) { scanFolder(resolver, folder) }
                .filter { it.bytes == -1L || it.bytes in 192L..33554432L }
                .sortedByDescending { it.uri.toString() == prefs.getString("lastRomUri", null) }
            if (games.isEmpty()) "没有可用游戏，请在设置中检查游戏目录。" else {
                hosting = kind
                ""
            }
        }
    }
    fun refreshRooms() {
        perform("正在加载联机大厅…") {
            rooms = withContext(Dispatchers.IO) { lobbyRooms(lobbyUrl(ctx)) }
            ""
        }
    }
    LaunchedEffect(lobbyPage) { if (lobbyPage) refreshRooms() }
    fun enterRoom(id: String, password: String) {
        if (!onlineNumber.matches(id) || password.length !in listOf(0, 4)) {
            notice = "请输入九位房间号，带锁房间需要四位密码"; return
        }
        perform("正在进入房间…") {
            val info = withContext(Dispatchers.IO) { lobbyRooms(lobbyUrl(ctx), id, password).single() }
            directEntry = false
            pass = password
            inside = info
            ""
        }
    }
    fun playIndependently(info: LobbyRoom) {
        perform("正在查找相同游戏…") {
            val folder = tree ?: return@perform "请先在设置中授权游戏目录"
            val local = withContext(Dispatchers.IO) { findRoomGame(resolver, scanFolder(resolver, folder), info.invite) }
            if (local == null && (info.solo || info.playing)) return@perform "请先准备同版本游戏，此房间暂不提供下载。"
            detail = info
            invitation = info.invite to local
            ""
        }
    }
    fun matchRoom(invite: RoomInvite, folder: Uri) {
        perform("正在查找相同的游戏…") {
            val local = withContext(Dispatchers.IO) {
                findRoomGame(resolver, scanFolder(resolver, folder), invite)
            }
            invitation = invite to local
            ""
        }
    }
    var pendingRoom by remember { mutableStateOf<RoomInvite?>(null) }
    val roomAccess = rememberLauncherForActivityResult(RequestPermission()) { granted ->
        val invite = pendingRoom
        pendingRoom = null
        val folder = tree
        if (granted && invite != null && folder != null) matchRoom(invite, folder)
        else denied = "局域网"
    }
    var tvTarget by remember { mutableStateOf<String?>(null) }
    var pendingData by remember { mutableStateOf<String?>(null) }
    val scan = rememberLauncherForActivityResult(ScanContract()) { result ->
        val code = result.contents
        val target = tree
        if (!roomScan && code?.startsWith("rapid-tv://") == true) {
            if (networkAllowed()) tvTarget = code else denied = "局域网"
        } else if (code != null && dataKind(code) == DataKind.APK) {
            if (!networkAllowed()) {
                denied = "局域网"
                return@rememberLauncherForActivityResult
            }
            apkCode = code
        } else if (code != null && roomScan && code.startsWith(onlineScheme)) {
            val info = parseInvite(code)
            if (info == null) notice = "无效的在线房间码"
            else {
                settingsPage = false
                lobbyPage = true
                directEntry = true
                number = info.address
                pass = ""
                notice = "已识别房间号，带锁房间请填写密码后进入"
            }
        } else if (code != null && !roomScan && dataKind(code) !in listOf(DataKind.GBA, DataKind.GBA_VIDEO)) {
            notice = "请使用汽水NDS模拟器的「扫码接收数据」接收 NDS 游戏或 ZIP"
        } else if (code != null && target == null) {
            pendingData = code
        } else if (code != null && target != null) {
            if (roomScan) {
                val invite = parseInvite(code)
                if (invite == null || invite.offer.isEmpty()) {
                    notice = "请扫描新版电脑或手机房间码。旧版房间请在游戏内扫码。"
                } else if (invite.offer.isNotEmpty() && Build.VERSION.SDK_INT >= 37 && !networkAllowed()) {
                    pendingRoom = invite
                    roomAccess.launch(Manifest.permission.ACCESS_LOCAL_NETWORK)
                } else matchRoom(invite, target)
                return@rememberLauncherForActivityResult
            }
            if (!networkAllowed()) {
                denied = "局域网"
                return@rememberLauncherForActivityResult
            }
            if (code.startsWith("litegba://") || code.startsWith("litevideo://")) fileCode = code
            else notice = "请扫描游戏、存档或录像分享码。"
        }
    }
    fun startScanner() {
        runCatching {
            scan.launch(ScanOptions().setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                .setPrompt(com.jdjy.feedback.uiText(if (roomScan) "扫描电脑或手机的联机房间码" else "扫码接收数据")).setBeepEnabled(false))
        }.onFailure { notice = "无法启动扫码，请检查相机。" }
    }
    val camera = rememberLauncherForActivityResult(RequestPermission()) { allowed ->
        if (allowed && granted(Manifest.permission.CAMERA)) startScanner() else denied = "相机"
    }
    fun checkCamera() {
        if (granted(Manifest.permission.CAMERA)) startScanner()
        else camera.launch(Manifest.permission.CAMERA)
    }
    val network = rememberLauncherForActivityResult(RequestPermission()) { allowed ->
        if (allowed && networkAllowed()) checkCamera() else denied = "局域网"
    }
    fun receive() {
        if (!roomScan && Build.VERSION.SDK_INT >= 37 && !networkAllowed())
            network.launch(Manifest.permission.ACCESS_LOCAL_NETWORK)
        else checkCamera()
    }
    val appSettings = rememberLauncherForActivityResult(StartActivityForResult()) {
        if ((roomScan || networkAllowed()) && granted(Manifest.permission.CAMERA)) receive()
        else notice = "请允许局域网和相机权限后再扫码。"
    }
    val last = remember(tree, generation) { prefs.getString("lastRomUri", null) }
    var externalMessage by remember(incoming) { mutableStateOf("") }
    var zipPrompt by remember { mutableStateOf<Pair<String, CompletableDeferred<Boolean>>?>(null) }
    suspend fun chooseReset(name: String): Boolean = withContext(Dispatchers.Main.immediate) {
        val reply = CompletableDeferred<Boolean>()
        zipPrompt = name to reply
        try { reply.await() } finally { zipPrompt = null }
    }
    var zipRomUri by rememberSaveable { mutableStateOf<Uri?>(null) }
    val pickState = rememberSavPicker({ notice = "系统文件选择器不可用" }) { game, uri ->
        perform("正在导入即时存档…") {
            withContext(Dispatchers.IO) { importLibraryStates(ctx, game, uri) }
        }
    }
    val pickSav = rememberSavPicker({ notice = "系统文件选择器不可用" }) { game, uri ->
        perform("正在导入 SAV…") {
            withContext(Dispatchers.IO) { importLibrarySav(ctx, game, uri) }
        }
    }
    val gameZipPicker = rememberLauncherForActivityResult(androidx.activity.result.contract.ActivityResultContracts.OpenDocument()) { uri ->
        val rom = zipRomUri
        zipRomUri = null
        if (uri != null && rom != null) perform("正在导入 ZIP…") {
            val imported = importGameZip(ctx, rom, uri) { chooseReset(it) }
            "已导入 $imported"
        }
    }
    var importAfterPicker by rememberSaveable { mutableStateOf(false) }
    val libraryPicker = rememberLauncherForActivityResult(androidx.activity.result.contract.ActivityResultContracts.OpenDocument()) { uri ->
        val folder = tree
        if (uri != null && folder != null) perform("正在导入文件…") {
            val result = withContext(Dispatchers.IO) {
                importLibraryFile(ctx, folder, uri, ::allowOverwrite, ::chooseReset)
            }
            settingsPage = false
            if (result.startsWith("已导入")) result else "已导入 $result"
        }
    }
    fun pickLibraryFile() = libraryPicker.launch(arrayOf("*/*"))
    val picker =
        rememberLauncherForActivityResult(StartActivityForResult()) { result ->
            val resumeImport = importAfterPicker
            importAfterPicker = false
            val resumeDownload = downloadAfterPicker
            downloadAfterPicker = false
            val resumeScan = receiveAfterPicker
            receiveAfterPicker = false
            if (result.resultCode != android.app.Activity.RESULT_OK) pendingData = null
            if (result.resultCode == android.app.Activity.RESULT_OK)
                result.data?.data?.let { uri ->
                    runCatching {
                            resolver.takePersistableUriPermission(
                                uri,
                                access,
                            )
                            val previous = tree
                            val settings = prefs.edit().putString("tree", uri.toString())
                            if (previous != uri) settings.remove("lastRomUri").remove("lastRomTitle")
                            settings.apply()
                            tree = uri
                            notice = ""
                            error = ""
                            if (previous != null && previous != uri)
                                runCatching { resolver.releasePersistableUriPermission(previous, access) }
                            if (pendingData != null) {
                                fileCode = pendingData
                                pendingData = null
                            } else if (resumeScan) receive()
                            if (resumeDownload) downloadDialog = true
                            if (resumeImport) pickLibraryFile()
                        }
                    .onFailure { error = "未能保存读写权限，请选择手机上的本地目录。" }
                }
        }
    fun choose(startScan: Boolean = false, startDownload: Boolean = false) {
        downloadAfterPicker = startDownload
        receiveAfterPicker = startScan
        // The picker can only focus a directory that exists. Scoped storage may
        // deny mkdir, in which case the user creates it inside DocumentsUI.
        if (tree == null && incoming == null) {
            runCatching { java.io.File(android.os.Environment.getExternalStorageDirectory(), GBA_PATH).mkdirs() }
        }
        val start =
            incoming?.let { externalParent(it) } ?: tree?.let {
                DocumentsContract.buildDocumentUriUsingTree(
                    it,
                    DocumentsContract.getTreeDocumentId(it),
                )
            }
                ?: gameStart(GBA_PATH)
        val intent =
            Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                .putExtra(Intent.EXTRA_LOCAL_ONLY, true)
                .putExtra(DocumentsContract.EXTRA_INITIAL_URI, start)
                .addFlags(
                    access or
                        Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION
                )
        runCatching { picker.launch(intent) }.onFailure { error = "设备缺少可用的系统文件选择器。" }
    }
    val lifecycleState by LocalLifecycleOwner.current.lifecycle.currentStateAsState()
    LaunchedEffect(pendingData) { if (pendingData != null && tree != null) choose() }
    fun receiveFile() {
        notice = ""
        roomScan = false
        receive()
    }
    val home = androidx.activity.compose.LocalActivity.current as HomeActivity
    val shortcut = home.receiveShortcut
    LaunchedEffect(shortcut, lifecycleState) {
        if (shortcut == null || lifecycleState != Lifecycle.State.RESUMED) return@LaunchedEffect
        home.receiveShortcut = null
        if (busy.isNotEmpty() || apkCode != null || fileCode != null) {
            notice = "请等待当前操作完成后再接收文件"
            return@LaunchedEffect
        }
        lobbyPage = false
        settingsPage = true
        receiveFile()
    }
    val notifications = rememberLauncherForActivityResult(RequestPermission()) { }
    val download by RomDownloadService.status.collectAsState()
    var migrate by rememberSaveable { mutableStateOf<Boolean?>(null) }
    migrate?.let { restore ->
        MigrationDialog(restore, GBA_PATH, tree?.let { mapOf("" to it) }.orEmpty(),
            blocked = { busy.isNotEmpty() || download.progress.isNotEmpty() || sending != null },
            activate = { dest ->
                check(prefs.edit().putString("tree", dest.toString())
                    .remove("lastRomUri").remove("lastRomTitle").commit())
            }) { dest ->
            migrate = null
            if (dest != null) {
                tree = dest
                error = ""
                notice = "游戏目录已更新"
            }
        }
    }
    LaunchedEffect(download.result, lifecycleState) {
        if (lifecycleState == Lifecycle.State.RESUMED && download.result.isNotEmpty()) {
            notice = download.result
            if (download.success) settingsPage = false
            generation++
            RomDownloadService.consume(download)
        }
    }
    val homeActive = !lobbyPage && !settingsPage && lifecycleState == Lifecycle.State.RESUMED
    LaunchedEffect(homeActive, tree, generation) {
        if (!homeActive) return@LaunchedEffect
        val folder = tree ?: return@LaunchedEffect
        pending = true
        error = ""
        try {
            require(resolver.persistedUriPermissions.any {
                it.uri == folder && it.isReadPermission && it.isWritePermission
            })
            games =
                withContext(Dispatchers.IO) { scanFolder(resolver, folder) }
                    .sortedByDescending { it.uri.toString() == last }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            games = emptyList()
            error = "请在「设置」中重新授权游戏目录。"
        } finally {
            pending = false
        }
    }
    LaunchedEffect(lifecycleState, notice) {
        if (lifecycleState == Lifecycle.State.RESUMED && notice.isNotEmpty()) {
            android.widget.Toast.makeText(ctx, com.jdjy.feedback.uiText(notice), android.widget.Toast.LENGTH_SHORT).show()
            notice = ""
        }
    }
    LaunchedEffect(homeActive, incoming, tree, games, pending) {
        val source = incoming ?: return@LaunchedEffect
        if (!homeActive || pending) return@LaunchedEffect
        val (match, notice) = withContext(Dispatchers.IO) {
            resolveExternal(resolver, source, games)
        }
        if (match != null) launch(match) else externalMessage = notice
    }
    val homeList = rememberLazyGridState()
    val lobbyList = rememberLazyGridState()
    val settingsList = rememberLazyGridState()
    watching?.let { (room, pin) ->
        val raw = remember(room) { java.net.Socket() }
        var frame by remember(room) { mutableStateOf<android.graphics.Bitmap?>(null) }
        var ended by remember(room) { mutableStateOf(false) }
        val replay = remember(room) { java.util.concurrent.atomic.AtomicReference<java.net.Socket>() }
        var reason by remember(room) { mutableStateOf("") }
        var mode by remember(room) { mutableStateOf("") }
        DisposableEffect(raw) { onDispose { runCatching { raw.close() }; runCatching { replay.getAndSet(null)?.close() } } }
        LaunchedEffect(raw) {
            try {
                withContext(Dispatchers.IO) {
                    if (preferReplay) {
                        try {
                            val folder = tree ?: throw ReplayFailure("请先授权游戏目录")
                            val local = findRoomGame(resolver, scanFolder(resolver, folder), room.invite)
                                ?: throw ReplayFailure("游戏目录中没有完全相同的 ROM")
                            val rom = requireNotNull(resolver.openInputStream(local.uri)).limited(room.size)
                            for (attempt in 0..2) {
                                ensureActive()
                                val socket = java.net.Socket()
                                replay.set(socket)
                                try {
                                    ensureActive()
                                    watchReplay(socket, lobbyUrl(ctx), room, pin, targetPlayer, rom) {
                                        mode = "ROM 重放 · "
                                        frame = it
                                    }
                                    return@withContext
                                } catch (e: ReplayFailure) {
                                    if (!e.retry || attempt == 2) throw e
                                    mode = "重试重放 · "
                                    delay(500L * (attempt + 1))
                                } finally {
                                    replay.compareAndSet(socket, null)
                                    runCatching { socket.close() }
                                }
                            }
                        } catch (e: CancellationException) { throw e }
                        catch (e: Exception) {
                            ensureActive()
                            reason = when (e) {
                                is ReplayFailure -> e.reason
                                is SecurityException -> "游戏目录授权失效"
                                is java.net.SocketTimeoutException -> "重放连接超时"
                                is java.io.IOException -> "重放连接中断或文件读取失败"
                                else -> "重放数据不兼容"
                            }
                            mode = "画面直播 · "
                        }
                        ensureActive()
                    }
                    watchGame(raw, lobbyUrl(ctx), room.id, pin, targetPlayer) { frame = it }
                }
            } catch (e: CancellationException) { throw e }
            catch (_: Exception) { ended = true }
        }
        WatchConsole(frame, ended, mode, reason) { watching = null }
        return
    }
    Box(Modifier.fillMaxSize()) {
        // Keep the shell in its native landscape proportions on the portrait shelf.
        Box(
            Modifier.layout { measurable, c ->
                val w = c.maxWidth
                val h = c.maxHeight
                val turn = h > w
                val surface =
                    measurable.measure(
                        if (turn) Constraints.fixed(h, w) else Constraints.fixed(w, h)
                    )
                layout(w, h) {
                    surface.placeWithLayer((w - surface.width) / 2, (h - surface.height) / 2) {
                        rotationZ = if (turn) 90f else 0f
                    }
                }
            }
        ) {
            ConsoleShell()
            Spacer(Modifier.fillMaxSize().background(palette.canvas.copy(if (palette.dark) .46f else .84f)))
        }
        Column(Modifier.fillMaxSize().safeDrawingPadding(), horizontalAlignment = Alignment.CenterHorizontally) {
            LazyVerticalGrid(
                columns = GridCells.Adaptive(if (settingsPage) 420.dp else 320.dp),
                modifier = Modifier.widthIn(max = if (settingsPage) 1080.dp else 1360.dp).fillMaxWidth().weight(1f),
                horizontalArrangement = Arrangement.spacedBy(10.dp),
                state = if (lobbyPage) lobbyList else if (settingsPage) settingsList else homeList,
                contentPadding = PaddingValues(16.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                if (lobbyPage) {
                    val visible = rooms.filter {
                        when (category) {
                            1 -> !it.playing
                            2 -> it.live
                            3 -> it.playing
                            else -> true
                        }
                    }
                    item(span = { GridItemSpan(maxLineSpan) }) { ConsolePanel {
                        Label("联机大厅", 20, ink, true)
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            Box(Modifier.weight(1f)) { MenuAction("我要直播", true) { chooseGame(16) } }
                            Box(Modifier.weight(1f)) { MenuAction("边玩边等") { chooseGame(32) } }
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            Box(Modifier.weight(1f)) { MenuAction("创建联机房") { chooseGame(0) } }
                            Box(Modifier.weight(1f)) { MenuAction("房间号加入", directEntry) { directEntry = !directEntry; number = ""; pass = "" } }
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            Box(Modifier.weight(1f)) { MenuAction("扫码加入") { roomScan = true; receive() } }
                            Box(Modifier.weight(1f)) { MenuAction("刷新") { refreshRooms() } }
                        }
                    } }
                    item(span = { GridItemSpan(maxLineSpan) }) { ConsolePanel {
                        ZuiWrap {
                            listOf("随便看看", "找队友", "有直播", "联机中").forEachIndexed { i, text ->
                                ConsoleAction(text, category == i) { category = i }
                            }
                        }
                    } }
                    if (visible.isEmpty()) item(span = { GridItemSpan(maxLineSpan) }) { ConsolePanel { Label("此分类暂无房间，可刷新或切换分类。", 15, sub) } }
                    items(visible, key = { it.id }) { room -> ConsolePanel {
                        Label(room.title.ifBlank { room.name }, 17, ink, true)
                        val kind = when {
                            room.playing -> "联机中"
                            room.waitingGame || room.solo -> "自己玩"
                            else -> "等待队友"
                        }
                        Label("$kind · ${room.liveCount} 人直播 · " + (if (room.locked) "密码房" else "开放房") + " · " + room.id, 14, accent)
                        Label(room.name + " · " + room.mode, 14, sub)
                        ConsoleAction("进入房间", true) {
                            number = room.id
                            pass = ""
                            if (!room.locked) enterRoom(room.id, "") else directEntry = true
                        }
                    } }
                } else if (settingsPage) {
                    item {
                        ConsolePanel(
                            modifier = Modifier.clickable(role = Role.Button) { support = true },
                            colors = if (palette.dark) listOf(Color(0xff532238), Color(0xff381d32)) else listOf(Color(0xffbf2948), Color(0xff881832)),
                        ) {
                            Label("♥  打赏", 16, Color.White, true)
                            Label("喜欢这款模拟器？欢迎请作者喝杯咖啡。", 14, Color(0xffffe8ec))
                        }
                    }
                    item { ConsolePanel {
                        AppearanceSelector()
                        SettingRow("电视模式", "横屏遥控操作，显示已授权目录和电视接收的游戏") { home.useTv(true) }
                        Label("联机与传输", 15, accent, true)
                        SettingRow("扫码加入房间", "扫描电脑或手机房间码，自动匹配游戏") {
                            notice = ""
                            roomScan = true
                            if (tree == null || error.isNotEmpty()) choose(startScan = true) else receive()
                        }
                        SettingRow("发送游戏或录像", "选择 ROM、存档或 MP4 生成分享码") {
                            val folder = tree
                            if (folder == null || error.isNotEmpty()) choose()
                            else perform("正在查找游戏…") {
                                manageGames = withContext(Dispatchers.IO) { scanFolder(resolver, folder) }
                                if (manageGames.isEmpty()) "游戏目录中还没有 ROM。" else ""
                            }
                        }
                        SettingRow("扫码接收数据", "接收文件，或扫电视接收码发送游戏、存档和 APK") {
                            receiveFile()
                        }
                    } }
                    item { ConsolePanel {
                        Label("游戏与存档", 15, accent, true)
                        SettingRow("游戏目录", tree?.let {
                            "当前目录 · " + DocumentsContract.getTreeDocumentId(it).replace("primary:", "内部存储 / ")
                        } ?: "默认 /$GBA_PATH，点击授权或更换") { choose() }
                        SettingRow("扫描游戏", "查找游戏库外的 GBA 和 ZIP，勾选后入库") {
                            if (tree == null || error.isNotEmpty()) choose() else scanning = true
                        }
                        SettingRow("目录迁移", "移动游戏、存档、录像和截图到新目录") { migrate = false }
                        SettingRow("存储路径还原", "迁移到内部存储 / $GBA_PATH") { migrate = true }
                        if (error.isNotEmpty()) Label(error, 14, palette.highlight)
                        SettingRow("导入游戏与存档", "支持 GBA、SAV、STATE 和 ZIP，单个存档按文件名归档") {
                            if (tree == null || error.isNotEmpty()) {
                                importAfterPicker = true
                                choose()
                            } else pickLibraryFile()
                        }
                        SettingRow("从链接下载", "支持 GBA 和 ZIP，后台下载到游戏目录") {
                            notice = ""
                            if (tree == null || error.isNotEmpty()) choose(startDownload = true)
                            else downloadDialog = true
                        }
                        if (autoOverwrite) SettingRow("同名 ROM", "已自动覆盖，点击恢复每次询问") {
                            saveOverwrite(false)
                        }
                        SettingRow("离开游戏时自动快存", "单机退到后台或返回游戏库时保存，不覆盖手动槽位", saveOnLeave) {
                            saveOnLeave = !saveOnLeave
                            prefs.edit().putBoolean(com.jdjy.feedback.AUTO_SAVE_KEY, saveOnLeave).apply()
                        }
                        SettingRow("启动时继续上次游戏", "主动返回游戏库后不续玩。建议同时开启自动快存和读取", continueOnLaunch) {
                            continueOnLaunch = !continueOnLaunch
                            prefs.edit().putBoolean(com.jdjy.feedback.CONTINUE_KEY, continueOnLaunch)
                                .remove(com.jdjy.feedback.ACTIVE_ROM).apply()
                        }
                        SettingRow("自动读取即时存档 · " + if (autoRead) "开" else "关",
                            if (autoRead) "启动时恢复最近有效的槽位" else "启动时使用游戏内存档") {
                            autoRead = !autoRead
                            prefs.edit().putBoolean("autoReadState", autoRead).apply()
                        }
                        SettingRow("同 ROM 只留 1 个视频", "录制或接收成功后，清除该游戏的旧录像", oneVideo) {
                            oneVideo = !oneVideo
                            prefs.edit().putBoolean("oneVideo", oneVideo).apply()
                        }
                        SettingRow("存档与录像", "查看游戏数据的保存位置和备份方法") { storageHelp = true }
                    } }
                    item { ConsolePanel {
                        Label("批量清理", 15, palette.danger, true)
                        for (target in listOf(DeleteTarget.SAVES, DeleteTarget.ROM, DeleteTarget.MOVIES, DeleteTarget.SHOTS)) {
                            SettingRow(target.bulkTitle(), when (target) {
                                DeleteTarget.ROM -> "仅删除游戏文件，保留存档、录像、截图和 ZIP"
                                DeleteTarget.SHOTS -> "仅清除游戏目录中带时间戳的截图"
                                DeleteTarget.SAVES -> "清除所有游戏的游戏内存档、即时存档及备份"
                                else -> "清除所有游戏的 MP4 录像和录制起点文件"
                            }) {
                                val folder = tree
                                if (folder == null) notice = "请先授权游戏目录。"
                                else perform("正在查找文件…") {
                                    val plan = withContext(Dispatchers.IO) { planCleanup(resolver, folder, target) }
                                    if (plan.files.isEmpty()) "没有可清除的文件。"
                                    else {
                                        cleanup = plan
                                        ""
                                    }
                                }
                            }
                        }
                    } }
                    item { ConsolePanel {
                        Label("应用分享", 15, accent, true)
                        SettingRow("发送本应用", "扫码分享当前安装的完整 APK") {
                            send(SendRequest(SendKind.APP))
                        }
                    } }
                    item { ConsolePanel {
                        SettingRow("联机大厅 URL", "设置中继地址或恢复默认大厅") { editLobby = true }
                    } }
                    item { ConsolePanel {
                        SettingRow("关于", "版本、作者与使用声明") { about = true }
                    } }
                } else {
                    if (incoming != null && externalMessage.isNotEmpty()) item(span = { GridItemSpan(maxLineSpan) }) {
                        ConsolePanel {
                            Label(externalMessage, 14, palette.highlight, true)
                            ConsoleAction("取消打开") { consume() }
                        }
                    }
                    if (message.isNotBlank()) item(span = { GridItemSpan(maxLineSpan) }) { Label(message, 14, ink) }
                    if (error.isNotEmpty()) item(span = { GridItemSpan(maxLineSpan) }) { Label(error, 14, palette.highlight) }
                    if (tree == null) item(span = { GridItemSpan(maxLineSpan) }) {
                        Label("请在「设置 → 游戏目录」中选择或新建「内部存储 / EGAME / GBA」。", 14, sub)
                    } else if (games.isEmpty() && !pending && error.isEmpty()) item(span = { GridItemSpan(maxLineSpan) }) {
                        Label("还没有游戏。打开「设置 → 扫描游戏」，查找手机里的 GBA 和 ZIP。", 14, ink)
                    }
                    if (games.isEmpty() && !pending) item(span = { GridItemSpan(maxLineSpan) }) {
                        Row(Modifier.fillMaxWidth()) {
                            MenuTile("刷新", true) {
                                if (tree == null) settingsPage = true else generation++
                            }
                        }
                    }
                }
                if (!settingsPage && !lobbyPage) items(games, key = { it.uri.toString() }) { game ->
                    val valid = game.bytes == -1L || game.bytes in 192L..33554432L
                    Row(
                        Modifier.fillMaxWidth()
                            .background(
                                Brush.linearGradient(palette.card),
                                RoundedCornerShape(17.dp),
                            )
                            .border(1.dp, palette.edge, RoundedCornerShape(17.dp))
                            .combinedClickable(
                                onClick = { if (valid) launch(game.uri) },
                                onLongClickLabel = "管理游戏、存档和录像",
                                onLongClick = { selected = game },
                            )
                            .padding(14.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(12.dp),
                    ) {
                        ControllerGlyph()
                        Column(Modifier.weight(1f)) {
                            Label(gameAlias(game.uri.toString(), game.name.dropLast(4)), 17, ink, true, literal=true)
                            val info =
                                if (game.bytes < 0) "GBA" else "%.1f MiB".format(game.bytes / 1048576.0)
                            Label(
                                when {
                                    !valid -> "文件大小异常，最大支持 32 MiB"
                                    game.uri.toString() == last -> "上次游玩  ·  " + info
                                    else -> info
                                },
                                13,
                                sub,
                            )
                        }
                        if (valid) Label("开始  ›", 15, palette.highlight, true)
                    }
                }
            }
            Row(Modifier.fillMaxWidth().background(panel).padding(10.dp),
                horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                listOf("首页", "联机大厅", "设置").forEachIndexed { index, label ->
                    val active = index == (if (settingsPage) 2 else if (lobbyPage) 1 else 0)
                    Box(
                        Modifier.weight(1f).background(
                            if (active) palette.selected else Color.Transparent, RoundedCornerShape(14.dp)
                        ).clickable(role = Role.Tab) { settingsPage = index == 2; lobbyPage = index == 1 }.height(48.dp),
                        contentAlignment = Alignment.Center
                    ) { Label(label, 16, if (active) palette.highlight else sub, true) }
                }
            }
        }
    }
    if (directEntry && busy.isEmpty()) ConsoleDialog(onDismissRequest = { directEntry = false }) {
        Column(Modifier.imePadding()) {
            ConsolePanel {
                Label("进入房间", 19, ink, true)
                com.zui.compose.ZuiInput(number, { number = it.filter { c -> c in '0'..'9' }.take(9) },
                    Modifier.fillMaxWidth(), placeholder = com.jdjy.feedback.uiText("九位房间号"))
                com.zui.compose.ZuiInput(pass, { pass = it.filter { c -> c in '0'..'9' }.take(4) },
                    Modifier.fillMaxWidth(), placeholder = com.jdjy.feedback.uiText("四位密码 · 无锁留空"))
                ZuiWrap {
                    ConsoleAction("取消") { directEntry = false; pass = "" }
                    ConsoleAction("进入", true) { enterRoom(number, pass) }
                }
            }
        }
    }
    hosting?.let { kind ->
        ConsoleDialog(onDismissRequest = { hosting = null }, scrollContent = false) {
            ConsolePanel {
                Label(when (kind) { 16 -> "我要直播"; 32 -> "边玩边等"; else -> "创建联机房" }, 19, ink, true)
                Label("选择游戏后可设置标题和密码", 14, sub)
                LazyColumn(Modifier.fillMaxWidth().weight(1f, fill = false)) {
                    items(games) { game ->
                        Box(Modifier.fillMaxWidth().clickable {
                            hosting = null
                            hostGame(game.uri, kind, false)
                        }.padding(vertical = 14.dp)) { Label(game.name, 16, ink, true) }
                    }
                }
                ConsoleAction("取消") { hosting = null }
            }
        }
    }
    if (denied.isNotEmpty()) ConsoleDialog(onDismissRequest = { denied = "" }) {
        ConsolePanel {
            Label("需要" + denied + "权限", 19, ink, true)
            Label(if (denied == "局域网") "请在应用权限中允许访问本地网络，以便连接电脑或手机。"
                else "请允许使用相机，以便扫码联机或接收文件。", 14, sub)
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                ConsoleAction("取消") { denied = "" }
                ConsoleAction("打开应用设置", true) {
                    denied = ""
                    appSettings.launch(Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                        Uri.fromParts("package", ctx.packageName, null)))
                }
            }
        }
    }
    cleanup?.let { plan ->
        val folder = tree ?: return@let
        ConsoleDialog(onDismissRequest = { cleanup = null }) {
            Column {
                ConsolePanel {
                    Label("确认${plan.target.bulkTitle()}？", 18, palette.danger, true)
                    Label("当前授权目录中共 ${plan.files.size} 个文件。${plan.target.detail}", 14, ink)
                    if (!plan.target.removesRom) Label("包括仅保留数据、已删除 ROM 的游戏。", 14, sub)
                    Label("共用目录的应用也会受到影响，操作无法撤销。", 14, sub)
                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        GameAction("取消") { cleanup = null }
                        GameAction("确认清空", true) {
                            cleanup = null
                            perform("正在删除…") {
                                withContext(Dispatchers.IO) { applyCleanup(resolver, folder, plan) }
                                if (plan.target.removesRom)
                                    prefs.edit().remove("lastRomUri").remove("lastRomTitle").apply()
                                "已清除 ${plan.files.size} 个文件。"
                            }
                        }
                    }
                }
            }
        }
    }
    if (editLobby) ConsoleDialog(onDismissRequest = { editLobby = false }) {
        var draft by rememberSaveable { mutableStateOf(url) }
        var invalid by rememberSaveable { mutableStateOf(false) }
        fun saveLobby(address: String?) {
            url = address ?: defaultLobby
            prefs.edit().putString("lobby", address).apply()
            rooms = emptyList()
            notice = if (address == null) "已恢复默认大厅" else "大厅地址已保存"
            editLobby = false
        }
        Column {
            ConsolePanel {
                Label("联机大厅 URL", 18, ink, true)
                Label("使用 TLS 中继。自建服务可在端口后附加 # 和公钥 SHA-256。", 13, sub)
                com.zui.compose.ZuiInput(draft, { draft = it.take(320); invalid = false },
                    Modifier.fillMaxWidth(), placeholder = defaultLobby)
                if (invalid) Label("地址格式示例 " + defaultLobby, 13, palette.danger)
                ActionList {
                    MenuAction("保存", true) {
                        val address = draft.trim()
                        if (runCatching { parseLobby(address) }.isSuccess) saveLobby(address)
                        else invalid = true
                    }
                    MenuAction("恢复默认") { saveLobby(null) }
                    MenuAction("取消") { editLobby = false }
                }
            }
        }
    }
    if (storageHelp) ConsoleDialog(onDismissRequest = { storageHelp = false }) {
        Column {
            ConsolePanel {
                Label("存档与录像", 19, ink, true)
                Label("存档、录像、截图和分享包都在游戏旁的同名文件夹中。例如 Game.gba 的存档是 Game/Game.sav。", 14, sub)
                Label("备份前先退出游戏，再一起复制 ROM 和同名文件夹。", 14, sub)
                ConsoleAction("知道了", true) { storageHelp = false }
            }
        }
    }
    if (manageGames.isNotEmpty()) ConsoleDialog(onDismissRequest = { manageGames = emptyList() }, scrollContent = false) {
        ConsolePanel {
            Label("选择要发送的游戏", 18, ink, true)
            LazyColumn(Modifier.weight(1f, fill = false), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                items(manageGames, key = { it.uri.toString() }) { game ->
                    ConsoleAction(game.name) {
                        manageGames = emptyList()
                        selected = game
                    }
                }
            }
            ConsoleAction("取消") { manageGames = emptyList() }
        }
    }
    if (tvTarget != null && sending == null) {
        var available by remember(tree) { mutableStateOf(games) }
        LaunchedEffect(tree) {
            tree?.let { folder ->
                available = withContext(Dispatchers.IO) {
                    runCatching { scanFolder(resolver, folder) }.getOrDefault(emptyList())
                }
            }
        }
        TvSendPicker(available, { tvTarget = null }, { send(it) })
    }
    selected?.let { game ->
        var media by remember(game) { mutableStateOf("正在检测存档") }
        LaunchedEffect(game) {
            media = withContext(Dispatchers.IO) {
                try { currentBatteryType(resolver, game) }
                catch (e: CancellationException) { throw e }
                catch (_: Exception) { "无法读取存档信息" }
            }
        }
        fun remove(target: DeleteTarget) {
            selected = null
            perform("正在删除…") {
                val count = withContext(Dispatchers.IO) { deleteCartridge(resolver, game, target) }
                if (target.removesRom && game.uri.toString() == last)
                    prefs.edit().remove("lastRomUri").remove("lastRomTitle").apply()
                when (target) {
                    DeleteTarget.SAVES -> if (count == 0) "没有可清除的存档。" else "已清除存档。"
                    DeleteTarget.SHOTS -> if (count == 0) "没有可清除的截图。" else "已清除截图。"
                    DeleteTarget.MOVIES -> if (count == 0) "没有可清除的录像。" else "已清除录像。"
                    DeleteTarget.ROM -> "已删除 ROM，保留游戏数据。"
                    DeleteTarget.ALL -> "已删除游戏及相关数据，其他文件不受影响。"
                }
            }
        }
        var deleting by remember(game) { mutableStateOf<DeleteTarget?>(null) }
        ConsoleDialog(onDismissRequest = { selected = null }) {
            Column {
                ConsolePanel {
                    Label(game.name, 17, ink, true)
                    Label(com.jdjy.feedback.uiText("存档类型") + " · " + com.jdjy.feedback.uiText(media),
                        14, accent, literal = true)
                    if (deleting == null) RenameGame("GBA", tree, game.uri.toString(), game.name,
                        action = { label, active, click -> MenuAction(label, active, click) }) {
                        selected = null
                        generation++
                    }
                    val target = deleting
                    if (target != null) {
                        Label("确认${target.title}？", 17, palette.danger, true)
                        Label(target.detail + "此操作会影响共用目录的应用，无法撤销。", 14, sub)
                        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                            GameAction("取消") { deleting = null }
                            GameAction(if (target.removesRom) "确认删除" else "确认清除", true) { remove(target) }
                        }
                    } else {
                        fun shareSave(states: Boolean) {
                            selected = null
                            perform("正在分享存档…") {
                                val chooser = withContext(Dispatchers.IO) { shareLibrarySave(ctx, game, states) }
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
                            GameAction("导入 SAV 存档") {
                                selected = null
                                pickSav(game)
                            }
                            GameAction("导入即时存档") {
                                selected = null
                                pickState(game)
                            }
                        }
                        Label("即时档全部打包分享，可导入单个 STATE 或 ZIP。按当前游戏改名并备份原档。", 13, sub)
                        Label("快速开房 · 无密码", 14, accent, true)
                        Label("直播会分享重放存档，联机还允许下载游戏和存档。", 13, sub)
                        ActionList {
                            MenuAction("快速直播", true) {
                                selected = null
                                hostGame(game.uri, 16, true)
                            }
                            MenuAction("快速联机（边等边播）") {
                                selected = null
                                hostGame(game.uri, 32, true)
                            }
                        }
                        Label("局域网发送", 14, accent, true)
                        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                            GameAction("ROM 和存档") { send(SendRequest(SendKind.BOTH, game)) }
                            GameAction("发送录像") {
                                selected = null
                                perform("正在查找录像…") {
                                    videosToSend = withContext(Dispatchers.IO) {
                                        val base = gameBase(game.name)
                                        GameFolder(resolver, game.uri, base).movies(base)
                                    }
                                    if (videosToSend.isEmpty()) "没有可发送的录像。" else ""
                                }
                            }
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                            GameAction("仅 ROM") { send(SendRequest(SendKind.ROM, game)) }
                            GameAction("仅存档") { send(SendRequest(SendKind.SAVES, game)) }
                        }
                        Label("对方在「设置 → 扫码接收数据」扫码", 13, sub)
                        if (!settingsPage) {
                            Spacer(Modifier.fillMaxWidth().height(1.dp).background(Color(0x448c87ce)))
                            Row {
                                GameAction("查看录像") {
                                    selected = null
                                    perform("正在查找录像…") {
                                        val movies = withContext(Dispatchers.IO) {
                                            val base = gameBase(game.name)
                                            GameFolder(resolver, game.uri, base).movies(base)
                                        }
                                        recordings = game to movies
                                        ""
                                    }
                                }
                            }
                            ctx.gameSources().getString(originKey("GBA", tree, game.name), null)?.let { source ->
                                ConsoleAction("从原始URL更新") {
                                    selected = null
                                    updateName = game.name
                                    link = source
                                    downloadDialog = true
                                }
                            }
                            Label("ZIP 分享包", 14, accent, true)
                            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                                GameAction("导出 ZIP") {
                                    selected = null
                                    perform("正在导出 ZIP…") {
                                        val chooser = withContext(Dispatchers.IO) { exportLibraryZip(ctx, game) }
                                        ctx.startActivity(chooser)
                                        "ZIP 已保存到游戏同名文件夹。"
                                    }
                                }
                                GameAction("导入 ZIP") {
                                    selected = null
                                    zipRomUri = game.uri
                                    gameZipPicker.launch(arrayOf("application/zip", "application/x-zip-compressed", "application/octet-stream"))
                                }
                            }
                            Label("按包内游戏名导入，包含截图和录像。", 13, sub)
                            Label("清除数据", 14, palette.danger, true)
                            for (option in listOf(DeleteTarget.SAVES, DeleteTarget.MOVIES, DeleteTarget.SHOTS)) {
                                Row { GameAction(option.title, true) { deleting = option } }
                            }
                            Label("删除游戏", 14, palette.danger, true)
                            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                                GameAction(DeleteTarget.ROM.title, true) { deleting = DeleteTarget.ROM }
                                GameAction(DeleteTarget.ALL.title, true) { deleting = DeleteTarget.ALL }
                            }
                        }
                        Row { GameAction("取消") { selected = null } }
                    }
                }
            }
        }
    }
    sending?.let { request ->
        SendDialog(request, tvTarget) { result -> sending = null; tvTarget = null; notice = result }
    }
    recordings?.let { (game, movies) ->
        RecordingBrowser(game, movies, close = { recordings = null }) { movie ->
            recordings = null
            perform("正在删除录像…") {
                val remaining = withContext(Dispatchers.IO) {
                    val base = gameBase(game.name)
                    val folder = GameFolder(resolver, game.uri, base)
                    folder.deleteRecording(movie)
                    folder.movies(base)
                }
                recordings = game to remaining
                "已删除录像。"
            }
        }
    }
    if (videosToSend.isNotEmpty()) ConsoleDialog(onDismissRequest = { videosToSend = emptyList() }, scrollContent = false) {
        ConsolePanel {
            Label("选择录像", 18, ink, true)
            LazyColumn(Modifier.weight(1f, fill = false), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                items(videosToSend) { movie ->
                    ConsoleAction(movie.name) { send(SendRequest(SendKind.VIDEO, movie)) }
                }
            }
            ConsoleAction("取消") { videosToSend = emptyList() }
        }
    }
    fileCode?.let { code ->
        val movie = code.startsWith("litevideo://")
        val folder = tree
        com.jdjy.updates.GameReceipt(if (movie) "MP4" else "GBA",
            if (movie && oneVideo) "接收成功后将清除同一游戏的旧录像。仅接收可信设备分享的内容。"
            else "仅接收可信设备分享的内容。文件保存到游戏目录，同名录像自动改名。",
            { com.jdjy.feedback.uiText(it) }, hidden = overwritePrompt != null || savePrompt != null,
            close = { fileCode = null }, completed = { settingsPage = false; generation++ }) { progress ->
            if (folder == null) throw com.jdjy.updates.ReceiptFailure("请先授权游戏目录。")
            try {
                if (movie) receiveMovie(ctx, folder, code, progress = progress)
                else receiveRom(resolver, folder, code, ::allowOverwrite, ::confirmSaves, progress = progress)
            } catch (e: ReceiveFailure) { throw com.jdjy.updates.ReceiptFailure(e.reason) }
            catch (_: RomConflict) { throw com.jdjy.updates.ReceiptFailure("存在同名游戏或文件，已取消接收，原文件已保留。") }
        }
    }
    apkCode?.let { code ->
        com.jdjy.updates.ApkReceipt(code, { com.jdjy.feedback.uiText(it) }, { apkCode = null }) {
            apkCode = null
            roomScan = false
            receive()
        }
    }
    if (downloadDialog) ConsoleDialog(onDismissRequest = { downloadDialog = false }) {
        Column {
            ConsolePanel {
                Label(if (updateName == null) "从链接下载" else "从原始URL更新", 19, ink, true)
                Label("输入 GBA 或单游戏 ZIP 直链，ROM 最大 32 MiB。可编辑原地址。", 14, sub)
                if(updateName==null) ConsoleAction("从本地导入游戏与存档") {
                    downloadDialog = false
                    pickLibraryFile()
                }
                com.zui.compose.ZuiInput(link, { link = it }, Modifier.fillMaxWidth(), placeholder = "https://…")
                if (link.trim().startsWith("http://", true)) Label("HTTP 未加密，请确认来源可信。", 13, palette.highlight)
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    ConsoleAction("取消") { downloadDialog = false }
                    ConsoleAction("下载", true) {
                        val address = link.trim()
                        val target = tree
                        if (address.isNotEmpty() && target != null) {
                            prefs.edit().putString("lastRomDownloadUrl", address).apply()
                            downloadDialog = false
                            notice = ""
                            try {
                                ctx.startForegroundService(Intent(ctx, RomDownloadService::class.java)
                                    .setData(target).putExtra("target", updateName).putExtra("url", address))
                                if (Build.VERSION.SDK_INT >= 33 && !granted(Manifest.permission.POST_NOTIFICATIONS)
                                    && !prefs.getBoolean("askedDownloadNotifications", false)) {
                                    prefs.edit().putBoolean("askedDownloadNotifications", true).apply()
                                    notifications.launch(Manifest.permission.POST_NOTIFICATIONS)
                                }
                            } catch (_: IllegalStateException) {
                                notice = "无法启动后台下载，请回到前台重试。"
                            }
                        }
                    }
                }
            }
        }
    }
    inside?.takeIf { watching == null && invitation == null }?.let { room ->
        val raw = remember(room) { java.net.Socket() }
        var members by remember(room) { mutableStateOf(Roster()) }
        var ended by remember(room) { mutableStateOf(false) }
        DisposableEffect(raw) { onDispose { runCatching { raw.close() } } }
        LaunchedEffect(raw) {
            try {
                withContext(Dispatchers.IO) { inspectRoom(raw, lobbyUrl(ctx), room.id, pass) { members = it } }
            } catch (e: CancellationException) { throw e }
            catch (_: Exception) { ended = true }
        }
        fun leave() { inside = null; pass = ""; refreshRooms() }
        ConsoleDialog(onDismissRequest = { leave() }, scrollContent = false) {
            ConsolePanel {
                Label(room.title.ifBlank { room.name }, 18, ink, true)
                Label(room.name + " · " + room.id, 14, sub)
                if (ended) Label("房间已关闭、已满或连接中断", 14, accent)
                else if (members.people.isEmpty()) Label("正在进入房间…", 14, sub)
                else {
                    GameCheckBox("优先 ROM 重放 · 需同版游戏", preferReplay) { preferReplay = it }
                    LazyColumn(Modifier.weight(1f, fill = false)) {
                        items(members.people, key = { it.id }) { person ->
                            Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                                Box(Modifier.weight(1f)) { Label(person.name + (if (person.id == members.me) "（我）" else "") + " · " + person.status, 15, ink) }
                                if (person.live) ConsoleAction("观看", true) {
                                    targetPlayer = person.id
                                    watching = room to pass
                                }
                            }
                        }
                    }
                }
                ActionList {
                    MenuAction("离开房间") { leave() }
                    if (!ended && members.people.isNotEmpty()) MenuAction("自己玩", true) { playIndependently(room) }
                }
            }
        }
    }
    invitation?.let { (invite, local) ->
        var copyProgress by remember(invite) { mutableStateOf(false) }
        ConsoleDialog(onDismissRequest = { invitation = null }) {
            Column {
                ConsolePanel {
                    Label(if (invite.offer.isEmpty()) "自己玩 · 同款游戏" else "加入局域网房间 · 2P", 18, ink, true)
                    Label(invite.address.substringBefore(':'), 15, accent, true)
                    val onlineInfo = detail?.takeIf { it.invite == invite }
                    val folder = tree ?: return@ConsolePanel
                    Label(onlineInfo?.name ?: local?.name ?: "手机缺少游戏", 15, ink)
                    Label(if (local == null) "本机缺少游戏，请先下载。" else "已匹配本机游戏。", 14, sub)
                    if (onlineInfo?.hasSaves == true || "/both/" in invite.offer)
                        GameCheckBox("同时导入房主存档", copyProgress) { copyProgress = it }
                    Label("联机时双方会同步游戏进度，请仅连接可信玩家。", 14, sub)
                    ActionList {
                        ConsoleAction("取消") { invitation = null }
                        if (onlineInfo == null || (!onlineInfo.solo && !onlineInfo.playing)) MenuAction("下载 ROM") {
                            invitation = null
                            perform("正在下载房间游戏…") {
                                val game = withContext(Dispatchers.IO) {
                                    if (onlineInfo != null) downloadRoom(lobbyUrl(ctx), onlineInfo, pass, copyProgress,
                                        resolver, folder, local, ::confirmSaves)
                                    else receiveRom(resolver, folder, invite.offer, confirmSaves = ::confirmSaves,
                                        room = invite, local = if (copyProgress) local else null, importSaves = copyProgress)
                                    findRoomGame(resolver, scanFolder(resolver, folder), invite)
                                }
                                invitation = invite to game
                                "下载完成"
                            }
                        }
                        MenuAction(if (onlineInfo == null) "开始联机" else "进入游戏", true) {
                            if (local != null) {
                                invitation = null
                                val auth = pass
                                pass = ""
                                join(local.uri, if (onlineInfo != null) invite.address + "#" + auth else invite.address)
                            } else notice = "请先下载 ROM"
                        }
                    }
                }
            }
        }
    }
    val question = savePrompt ?: overwritePrompt ?: download.question
    question?.let { (name, reply) ->
        var skip by remember(reply) { mutableStateOf(false) }
        val joining = roomScan && savePrompt?.second === reply
        ConsoleDialog(onDismissRequest = { if (joining) reply.completeExceptionally(ReceiveFailure("已取消加入")) else reply.complete(false) }) {
            Column {
                ConsolePanel {
                    val importing = savePrompt?.second === reply
                    Label(if (importing) "覆盖手机存档？" else "覆盖同名 ROM？", 18, ink, true)
                    Label(name, 15, accent, true)
                    if (importing) Label("覆盖前备份为 .before-pc，未传输的槽位保留。", 14, sub)
                    else {
                        Label("只替换游戏文件，保留存档和录像。", 14, sub)
                        GameCheckBox("不再提示，自动覆盖", skip) { skip = it }
                    }
                    if (joining) {
                        GameCheckBox("用房主存档覆盖本地进度", skip) { skip = it }
                        ZuiWrap {
                            ConsoleAction("取消") { reply.completeExceptionally(ReceiveFailure("已取消加入")) }
                            ConsoleAction(if (skip) "覆盖并加入" else "保留并加入", true) { reply.complete(skip) }
                        }
                    } else Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        ConsoleAction("取消") { reply.complete(false) }
                        ConsoleAction("覆盖", true) {
                            if (skip) saveOverwrite(true)
                            reply.complete(true)
                        }
                    }
                }
            }
        }
    }
    zipPrompt?.let { (name, reply) ->
        var reset by remember(reply) { mutableStateOf(false) }
        fun cancel() { reply.cancel() }
        ConsoleDialog(onDismissRequest = { cancel() }) {
            ConsolePanel {
                Label("导入 ZIP", 18, ink, true)
                Label(name, 16, accent, true, literal = true)
                GameCheckBox("完全清空现有ROM", reset) { reset = it }
                if (reset) Label("将删除此 ROM 和整个同名目录，包括存档、录像、截图和其他文件。此操作无法撤销。", 14, palette.danger)
                else Label("只覆盖同名文件，保留其他本地数据。", 14, sub)
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    GameAction("取消") { cancel() }
                    GameAction(if (reset) "清空并导入" else "导入 ZIP", reset) { reply.complete(reset) }
                }
            }
        }
    }
    StorageWelcome(tree == null, error) { choose() }
    if (scanning) tree?.let { destination ->
        GameScanDialog(destination) { imported ->
            scanning = false
            if (imported) settingsPage = false
            generation++
        }
    }
    val operation = busy.ifEmpty { download.progress }
    if (operation.isNotEmpty() && question == null && zipPrompt == null) ConsoleDialog(onDismissRequest = {}) {
        ConsolePanel {
            Label(operation, 16, ink, true)
            if (busy.isEmpty() && download.cancellable) ConsoleAction("取消下载") { RomDownloadService.queue.cancel() }
        }
    }
}

@Composable
private fun RowScope.GameAction(title: String, destructive: Boolean = false, click: () -> Unit) {
    val shape = RoundedCornerShape(12.dp)
    Box(Modifier.weight(1f).heightIn(min = 48.dp)
        .background(if (destructive) palette.danger.copy(.12f) else palette.raised, shape)
        .border(1.dp, if (destructive) Color(0x66ff909e) else Color(0x488c87ce), shape)
        .clickable(role = Role.Button, onClick = click).padding(8.dp),
        contentAlignment = Alignment.Center) {
        Label(title, 14, if (destructive) palette.danger else ink, true)
    }
}

@Composable
private fun SettingRow(title: String, description: String, checked: Boolean? = null, onClick: () -> Unit) {
    val shape = RoundedCornerShape(14.dp)
    Row(
        Modifier.fillMaxWidth()
            .background(palette.raised, shape)
            .border(1.dp, Color(0x488c87ce), shape)
            .then(if (checked == null) Modifier.clickable(role = Role.Button, onClick = onClick)
                else Modifier.toggleable(checked, role = Role.Switch) { onClick() })
            .padding(horizontal = 14.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(3.dp)) {
            Label(title, 16, ink, true)
            androidx.compose.foundation.text.BasicText(
                com.jdjy.feedback.uiText(description),
                style = androidx.compose.ui.text.TextStyle(
                    color = sub,
                    fontSize = 13.sp,
                    lineHeight = 20.sp,
                ),
                maxLines = 1,
                overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
            )
        }
        if (checked == null) Label("›", 23, palette.highlight, true)
        else Box(Modifier.size(44.dp, 26.dp)
            .background(if (checked) accent else Color(0xff646176), RoundedCornerShape(13.dp))
            .padding(3.dp), contentAlignment = if (checked) Alignment.CenterEnd else Alignment.CenterStart) {
            Box(Modifier.size(20.dp).background(if (checked) panel else Color.White, RoundedCornerShape(10.dp)))
        }
    }
}

@Composable
private fun ControllerGlyph() {
    val tint = accent
    Canvas(Modifier.size(52.dp).background(tint.copy(.13f), RoundedCornerShape(16.dp)).padding(10.dp)) {
        scale(size.width / 32, pivot = Offset.Zero) {
            drawRoundRect(tint, Offset(2f, 7f), Size(28f, 18f), CornerRadius(7f), Stroke(2.3f))
            drawLine(tint, Offset(6f, 16f), Offset(12f, 16f), 2.4f, StrokeCap.Round)
            drawLine(tint, Offset(9f, 13f), Offset(9f, 19f), 2.4f, StrokeCap.Round)
            drawCircle(tint, 1.8f, Offset(21f, 18f))
            drawCircle(tint, 1.8f, Offset(25f, 14f))
        }
    }
}

@androidx.compose.runtime.Composable
private fun SupportButton(open: () -> Unit) {
    Box(Modifier.fillMaxWidth(), contentAlignment = androidx.compose.ui.Alignment.Center) {
        Box(
            Modifier.sizeIn(minHeight = 48.dp).clickable(onClick = open),
            contentAlignment = androidx.compose.ui.Alignment.Center,
        ) {
            Label(
                "♥  打赏", 15, Color(0xffff8296), true,
                Modifier.background(Color(0xff502138), androidx.compose.foundation.shape.RoundedCornerShape(18.dp))
                    .padding(horizontal = 14.dp, vertical = 6.dp),
            )
        }
    }
}

private fun DeleteTarget.bulkTitle() = when (this) {
    DeleteTarget.SAVES -> "清空全部存档"
    DeleteTarget.ROM -> "清空全部 ROM"
    DeleteTarget.MOVIES -> "清空全部录像"
    DeleteTarget.SHOTS -> "清空全部截图"
    DeleteTarget.ALL -> error("不支持批量删除全部数据")
}

@Composable
private fun RecordingBrowser(
    game: Cartridge, movies: List<Cartridge>, close: () -> Unit, delete: (Cartridge) -> Unit,
) {
    val ctx = LocalContext.current
    var selected by remember(game) { mutableStateOf<Cartridge?>(null) }
    var confirming by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf("") }
    val movie = selected
    fun back() {
        error = ""
        when {
            confirming -> confirming = false
            selected != null -> selected = null
            else -> close()
        }
    }
    ConsoleDialog(onDismissRequest = { back() }, scrollContent = movie != null) {
        ConsolePanel {
            if (movie == null) {
                Label("录像列表 · " + gameBase(game.name), 17, ink, true)
                if (movies.isEmpty()) Label("该游戏暂无录像。", 14, sub)
                LazyColumn(Modifier.weight(1f, fill = false), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    items(movies, key = { it.uri.toString() }) { item ->
                        SettingRow(item.name.removePrefix(gameBase(game.name) + "-"),
                            android.text.format.Formatter.formatFileSize(ctx, item.bytes)) { selected = item }
                    }
                }
                MenuAction("关闭", true, close)
            } else {
                Label(movie.name, 16, ink, true)
                if (confirming) {
                    Label("确认删除这条录像及其录制起点文件？此操作无法撤销。", 14, sub)
                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        GameAction("取消") { back() }
                        GameAction("确认删除", true) { delete(movie) }
                    }
                } else {
                    if (error.isNotEmpty()) Label(error, 14, palette.danger)
                    MenuAction("播放", true) {
                        error = ""
                        ctx.startActivity(Intent(ctx, RecordingPlayerActivity::class.java).setData(movie.uri))
                    }
                    MenuAction("分享") {
                        runCatching { ctx.startActivity(shareFile(movie.uri, movie.name, "video/mp4", "分享录像")) }
                            .onFailure { error = "无法打开系统分享，请检查文件和权限。" }
                    }
                    Row { GameAction("删除", true) { confirming = true } }
                    MenuAction("返回录像列表") { back() }
                }
            }
        }
    }
}

@Composable
internal fun AppearanceSelector() {
    val mode = LocalAppearance.current
    val change = LocalSetAppearance.current
    Label("深色模式", 16, ink, true)
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Appearance.entries.forEach { option ->
            Box(Modifier.weight(1f).background(
                if (mode == option) palette.primary else palette.raised, RoundedCornerShape(12.dp))
                .selectable(mode == option, role = Role.RadioButton) { change(option) }
                .heightIn(min = 48.dp), contentAlignment = Alignment.Center) {
                Label(option.title, 14, if (mode == option) palette.onPrimary else ink, true)
            }
        }
    }
}
