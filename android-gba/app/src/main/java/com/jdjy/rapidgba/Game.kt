package com.jdjy.rapidgba

import com.jdjy.theme.*
import com.jdjy.stream.scanButton

import com.jdjy.feedback.*
import android.graphics.Bitmap
import android.media.*
import android.net.Uri
import android.os.SystemClock
import android.util.AtomicFile
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.*
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.*
import androidx.compose.ui.unit.*
import androidx.core.view.*
import androidx.lifecycle.*
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.zui.compose.*
import java.io.*
import java.util.concurrent.atomic.AtomicInteger
import kotlinx.coroutines.*
import kotlinx.coroutines.sync.withLock

internal object Engine {
    init {
        System.loadLibrary("litegba")
    }

    external fun mediaTags(rom: ByteArray): Int
    private external fun openCore(rom: ByteArray, save: ByteArray, forceFlash: Boolean, expectSram: Boolean): Long
    fun open(rom: ByteArray, save: ByteArray): Long {
        val profile = CartridgeSaves(rom)
        return openCore(rom, profile.prepare(save), profile.hardware == SaveHardware.FLASH_1M,
            profile.hardware == SaveHardware.SRAM)
    }

    external fun close(h: Long)
    external fun connect(h: Long, peer: Long, host: Boolean, epoch: Long, wireless: Boolean): Boolean
    external fun checksum(h: Long, full: Boolean): Int

    external fun rumble(h: Long): Boolean
    external fun batteryDue(h: Long, periodic: Boolean): Boolean
    external fun frame(h: Long, keys: Int, count: Int, pixels: IntArray, sound: ShortArray): Int

    external fun yuv(
        pixels: IntArray, width: Int, height: Int,
        y: java.nio.ByteBuffer, yr: Int, ys: Int,
        u: java.nio.ByteBuffer, ur: Int, us: Int,
        v: java.nio.ByteBuffer, vr: Int, vs: Int,
    ): Boolean

    external fun dump(h: Long, instant: Boolean): ByteArray?

    external fun idleFlashCopy(h: Long, source: ByteArray, expectedCrc: Int): ByteArray?
    external fun restore(h: Long, state: ByteArray?): Boolean
}

internal const val GBA_ROM_LIMIT = 64 * 1024 * 1024
internal fun fitsRomStorage(size:Long) = size in 0L..33554432L || size==GBA_ROM_LIMIT.toLong()
internal fun supportedRomSize(size:Long) = size>=192 && fitsRomStorage(size)

fun InputStream.limited(max: Int): ByteArray = use {
    // Avoid growing a second 64 MiB buffer for expanded cartridges.
    if (max == GBA_ROM_LIMIT && available() >= max) {
        val bytes = ByteArray(max)
        java.io.DataInputStream(this).readFully(bytes)
        require(read() == -1)
        return@use bytes
    }
    val out = ByteArrayOutputStream()
    val buf = ByteArray(32768)
    while (true) {
        val n = read(buf)
        if (n < 0) break
        require(n <= max - out.size())
        out.write(buf, 0, n)
    }
    out.toByteArray()
}

fun File.atomic(bytes: ByteArray) {
    val target = AtomicFile(this)
    val stream = target.startWrite()
    try {
        stream.write(bytes)
        target.finishWrite(stream)
    } catch (e: Exception) {
        target.failWrite(stream)
        throw e
    }
}

@Composable
fun GamePage(incoming: Uri?, consume: () -> Unit, exit: () -> Unit) {
    val ctx = LocalContext.current
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    val feedback = remember(ctx) { GbaFeedback(ctx) }
    var adjustingStrength by remember { mutableStateOf(false) }
    androidx.lifecycle.compose.LifecycleResumeEffect(feedback) {
        onPauseOrDispose { feedback.stop() }
    }
    val prefs = remember { ctx.getSharedPreferences("library", 0) }
    val activity = androidx.activity.compose.LocalActivity.current as HomeActivity
    val tv = activity.television
    val deckOptions=LocalDeckOptions.current
    var immersive by remember { mutableStateOf(prefs.getBoolean("tvImmersive", true)) }
    val reopening = remember {
        if (incoming == null && activity.receiveShortcut == null &&
            activity.intent.action == android.content.Intent.ACTION_MAIN)
            prefs.activeGame() else null
    }
    var rom by remember { mutableStateOf(reopening) }
    var connection by remember { mutableStateOf<GbaLink?>(null) }
    var linkDialog by remember { mutableStateOf(false) }
    var disconnect by remember { mutableStateOf(false) }
    var address by remember { mutableStateOf("") }
    var publicTitle by remember { mutableStateOf("") }
    var lockRoom by remember { mutableStateOf(false) }
    var roomKind by remember { mutableIntStateOf(0) }
    var spectators by remember { mutableStateOf(false) }
    var replayAtStart by remember { mutableStateOf(false) }
    var allowFiles by remember { mutableStateOf(false) }
    var guestPass by remember { mutableStateOf("") }
    var onlineRoom by remember { mutableStateOf(false) }
    var wirelessRoom by remember { mutableStateOf(false) }
    var roomCode by remember { mutableStateOf("") }
    var scanHint by remember { mutableStateOf("") }
    var session by remember { mutableIntStateOf(0) }
    var speed by remember { mutableIntStateOf(1) }
    var pause by remember { mutableStateOf(false) }
    val cast = remember(session) { com.jdjy.stream.StreamHost(activity,"gba") }
    val castAction = cast.scanButton({ pause=false },{ pause=true })
    LaunchedEffect(rom) { if (rom==null) cast.stop() }
    var slot by remember {
        mutableIntStateOf(if (reopening != null) prefs.getInt("gbaActiveSlot", 1).coerceIn(1, com.jdjy.feedback.SLOT_COUNT) else 1)
    }
    var msg by remember { mutableStateOf("") }
    val keys = remember { AtomicInteger() }
    val hardware = remember { AtomicInteger() }
    var heldSpeed by remember { mutableStateOf(false) }
    var configure by remember { mutableStateOf(false) }
    val command = remember { AtomicInteger() }
    val display = remember(session) { GbaDisplay() }
    var ready by remember { mutableStateOf(false) }
    var title by remember { mutableStateOf("") }
    var occupied by remember { mutableStateOf(emptySet<Int>()) }
    var mute by remember { mutableStateOf(prefs.getBoolean("mute", false)) }
    var prompt by remember { mutableStateOf<CompletableDeferred<RecordingChoice>?>(null) }
    var sharing by remember { mutableStateOf(false) }
    var recordedSeconds by remember { mutableIntStateOf(0) }
    var recording by remember { mutableStateOf(false) }
    var fullScreen by remember { mutableStateOf(prefs.getBoolean("captureWindow", true)) }
    var showInputs by remember { mutableStateOf(prefs.getBoolean("captureInputs", true)) }
    var choosingAudio by remember { mutableStateOf(false) }
    var denied by remember { mutableStateOf(false) }
    val microphone = android.Manifest.permission.RECORD_AUDIO
    var pendingVoice by remember { mutableStateOf<Boolean?>(null) }
    fun startRecording(withVoice: Boolean) {
        if (ready && choosingAudio) {
            pendingVoice = withVoice
        }
    }
    fun cancelRecordingStart() {
        pendingVoice = null
        choosingAudio = false
    }
    LaunchedEffect(pendingVoice, session) {
        val withVoice = pendingVoice ?: return@LaunchedEffect
        lifecycle.withResumed { }
        if (ready && choosingAudio) command.set(if (withVoice) 8 else 9)
        cancelRecordingStart()
    }
    val requestMic = rememberLauncherForActivityResult(RequestPermission()) { granted ->
        if (granted) startRecording(true) else denied = true
    }
    fun toggleRecording() {
        if (recording) command.compareAndSet(0, 6)
        else if (ready) {
            denied = false
            choosingAudio = true
        }
    }
    var editing by remember { mutableStateOf(false) }
    var autoHide by remember { mutableStateOf(prefs.getBoolean("autoHideGameKeys", false)) }
    val hideKeys = deckOptions.hideAll
    var landscapeZoom by remember { mutableIntStateOf(prefs.getInt("landscapeZoom",0)) }
    var portraitZoom by remember { mutableIntStateOf(prefs.getInt("portraitZoom", -1)) }
    var fit by remember { mutableStateOf(prefs.getBoolean("fit", true)) }
    var portrait by remember { mutableStateOf(prefs.getBoolean("portrait", true)) }
    var flat by remember { mutableStateOf(prefs.getBoolean("flatKeys", false)) }
    var stretch by remember { mutableStateOf(prefs.getBoolean("stretch", false)) }
    var menuPage by remember { mutableIntStateOf(0) }
    var saves by remember { mutableStateOf(false) }
    val filters = com.jdjy.feedback.DisplayFilters.names
    var filter by remember {
        val old = when (prefs.getInt("filter", 0)) { 1 -> 3; 2 -> 4; else -> 0 }
        mutableIntStateOf(prefs.getInt("displayFilter", old).coerceIn(filters.indices))
    }
    var choosingFilter by remember { mutableStateOf(false) }
    fun selectFilter(index: Int) {
        filter = index
        prefs.edit().putInt("displayFilter", filter).apply()
    }
    var importing by remember { mutableStateOf<Uri?>(null) }
    var confirm by remember { mutableStateOf(false) }
    val serial = remember { kotlinx.coroutines.sync.Mutex() }
    val savePicker =
        rememberLauncherForActivityResult(OpenDocument()) {
            if (it != null) {
                importing = it
                confirm = true
            }
        }
    val exporter =
        rememberLauncherForActivityResult(CreateDocument("application/octet-stream")) { uri ->
            if (uri != null) {
                importing = uri
                command.set(5)
            }
        }
    var background by remember { mutableStateOf(prefs.getBoolean("gameBackground", false)) }
    val soloService = remember { android.content.Intent(ctx, GbaSoloService::class.java) }
    DisposableEffect(rom, connection, background) {
        val useService = rom != null && connection == null && background
        if (useService) {
            runCatching { androidx.core.content.ContextCompat.startForegroundService(ctx, soloService) }.onFailure {
                background = false
                msg = "后台服务启动失败，请回到前台后重新开启"
            }
        }
        onDispose { if (useService) ctx.stopService(soloService) }
    }
    val service = remember { android.content.Intent(ctx, GbaLinkService::class.java) }
    DisposableEffect(connection) {
        val active = connection
        onDispose {
            if (active != null) {
                active.close()
                ctx.stopService(service)
            }
        }
    }
    var pendingLan by remember { mutableStateOf<Boolean?>(null) }
    var grantedLan by remember { mutableStateOf(false) }
    val localAccess = rememberLauncherForActivityResult(RequestPermission()) { granted ->
        if (granted) grantedLan = true else {
            pendingLan = null
            scanHint = "请允许访问本地网络后再联机"
        }
    }
    var joining by remember { mutableStateOf(false) }
    fun setupRoom(kind: Int) {
        if (recording) { msg = "请先停止录制"; return }
        joining = kind == -2
        onlineRoom = kind >= 0
        roomKind = kind.coerceAtLeast(0)
        address = ""
        guestPass = ""
        publicTitle = ""
        lockRoom = false
        spectators = onlineRoom
        replayAtStart = onlineRoom
        allowFiles = kind == 32
        scanHint = ""
        linkDialog = true
    }
    fun beginLink(host: Boolean) {
        if (onlineRoom && !host && !onlineNumber.matches(address.trim())) {
            scanHint = "请输入 9 位在线房间号"
            return
        }
        if (onlineRoom && !host && guestPass.isNotEmpty() && guestPass.length != 4) {
            scanHint = "密码为四位数字，无密码请留空"
            return
        }
        if (!onlineRoom && android.os.Build.VERSION.SDK_INT >= 37 &&
            ctx.checkSelfPermission(android.Manifest.permission.ACCESS_LOCAL_NETWORK) !=
                android.content.pm.PackageManager.PERMISSION_GRANTED) {
            pendingLan = host
            localAccess.launch(android.Manifest.permission.ACCESS_LOCAL_NETWORK)
            return
        }
        try {
            androidx.core.content.ContextCompat.startForegroundService(ctx, service)
        } catch (_: Exception) {
            msg = "无法启动联机后台服务，请返回前台重试"
            return
        }
        linkDialog = false
        roomCode = ""
        pause = false
        ready = false
        heldSpeed = false
        speed = 1
        keys.set(0)
        hardware.set(0)
        command.set(0)
        connection = GbaLink(host, address.trim(), onlineRoom).apply {
            wireless = host && wirelessRoom && (!onlineRoom || roomKind != 16)
            lobby = lobbyUrl(ctx)
            roomTitle = publicTitle.trim()
            this.activity = when {
                !onlineRoom -> 0
                !host || (roomKind == 0 && replayAtStart) -> 32
                else -> roomKind
            }
            shareSaves = allowFiles && this.activity != 16
            allowWatch = host && (spectators || this.activity == 16)
            startReplay = host && allowWatch && this.activity != 0 && replayAtStart
            password = if (!onlineRoom) "" else if (!host) guestPass else if (lockRoom)
                java.security.SecureRandom().nextInt(10000).toString().padStart(4, '0') else ""
        }
        spectators = false
        replayAtStart = false
        allowFiles = false
        lockRoom = false
        guestPass = ""
        session++
    }
    LaunchedEffect(grantedLan) {
        if (grantedLan) {
            grantedLan = false
            val host = pendingLan
            pendingLan = null
            if (host != null && linkDialog) beginLink(host)
        }
    }
    val scanner = rememberLauncherForActivityResult(com.journeyapps.barcodescanner.ScanContract()) { result ->
        val code = result.contents ?: return@rememberLauncherForActivityResult
        val value = parseInvite(code)?.address
        if (value == null) {
            scanHint = "请扫描双人联机房间码，不能用 ROM 分享码"
        } else {
            onlineRoom = onlineNumber.matches(value)
            address = value
            scanHint = "房间地址已识别，确认是可信玩家后点加入房间"
        }
    }
    fun scanRoom() {
        runCatching {
            scanner.launch(com.journeyapps.barcodescanner.ScanOptions()
                .setDesiredBarcodeFormats(com.journeyapps.barcodescanner.ScanOptions.QR_CODE)
                .setBeepEnabled(false).setPrompt(com.jdjy.feedback.uiText("扫描电脑或手机的 GBA 联机房间码")))
        }.onFailure { scanHint = "无法启动扫码，请手动输入地址" }
    }
    val camera = rememberLauncherForActivityResult(RequestPermission()) {
        if (it) scanRoom() else scanHint = "请允许访问相机或手动输入地址"
    }
    fun endLink() {
        connection?.close()
        connection = null
        ready = false
        pause = false
        disconnect = false
        session++
        rom = null
        msg = "联机已结束"
    }
    fun launch(uri: Uri) {
        rom = uri
        linkDialog = false
        pause = false
        session++
        command.set(0)
        recording = false
        keys.set(0)
        ready = false
    }
    val tools = remember(session) { GbaTools(ctx) }
    val pad = remember(tools) { com.jdjy.controller.Controller(ctx,com.jdjy.controller.PadLayout.GBA,tools.macros.track) }
    var capture by remember(session) { mutableStateOf<Boolean?>(null) }
    LaunchedEffect(session) {
        menuPage = 0
        val file = rom ?: return@LaunchedEffect
        val link = connection
        prefs.edit().remove(ACTIVE_ROM).apply()
        ready = false
        msg = "正在载入…"
        try {
            withContext(Dispatchers.IO) {
                serial.withLock {
                    val bytes = ctx.contentResolver.openInputStream(file)!!.limited(GBA_ROM_LIMIT)
                    val name = requireNotNull(ctx.contentResolver
                        .query(file, arrayOf("_display_name"), null, null, null)
                        ?.use { if (it.moveToFirst()) it.getString(0) else null })
                    if (link == null) tools.load(bytes)
                    val base = gameBase(name)
                    title = base
                    val folder = GameFolder(ctx.contentResolver, file, base)
                    val sav = BatterySave(folder, "$base.sav", bytes)
                    val slots = InstantSlots(folder, base)
                    val migration = runCatching { slots.scan() }
                    occupied = migration.getOrDefault(emptySet())
                    val profile = sav.profile
                    val original = sav.load()
                    var importedSave = false
                    var last = profile.prepare(original)
                    val upgraded = last !== original
                    if (upgraded) {
                        profile.verify(last)
                        sav.save(last)
                    }
                    // A later auto-detection by the core must not silently resize a
                    // pre-existing, unidentified save.
                    val expectedSize = last.size
                    val protectedLayout = profile.protectedLayout
                    val writer = BatteryWriter(last) { snapshot ->
                        if (expectedSize != 0 && snapshot.size != expectedSize &&
                            !(expectedSize == 131072 && snapshot.size == 131088)) throw SaveFailure()
                        sav.save(snapshot)
                    }
                    val saveOnLeave = link == null && prefs.getBoolean(AUTO_SAVE_KEY, false)
                    var video: GameVideo? = null
                    var linkMovie: LinkMovie? = null
                    var recordingStart: RecordingStart? = null
                    fun exportRecording(): Pair<String, Uri>? {
                        val active = video ?: return null
                        video = null
                        recording = false
                        val start = requireNotNull(recordingStart)
                        recordingStart = null
                        try {
                            val temp = active.finish()
                            try {
                                return start.movie to folder.exportMovie(ctx, temp, start.movie)
                            } finally {
                                temp.delete()
                            }
                        } catch (e: Exception) {
                            folder.discardStart(start)
                            throw e
                        }
                    }
                    fun finishRecording(): String {
                        return runCatching {
                            exportRecording()
                            "MP4 已保存到游戏同名文件夹"
                        }.getOrElse { "录像导出失败，请检查目录权限和可用空间" }
                    }
                    val autoRead = !upgraded && link == null && prefs.getBoolean("autoReadState", true) &&
                        (!protectedLayout || last.isNotEmpty() && !profile.empty(last))
                    val candidates = if (autoRead && occupied.isNotEmpty())
                        runCatching {
                            val after = if (protectedLayout) folder.find("$base.sav")?.let(folder::modified) else sav.importedAt()
                            slots.recent(includeAuto = true, after = after)
                        }.getOrDefault(emptySequence())
                    else emptySequence()
                    val resumed = if (link == null) openGame(bytes, last, candidates).let {
                        if (it.slot > 0 && (session != 0 || reopening == null)) slot = it.slot
                        it.handle to it.slot
                    } else null
                    var h = resumed?.first ?: 0L
                    var speaker: AudioTrack? = null
                    fun battery(): ByteArray? {
                        val image = if (link != null) link.save() else Engine.dump(h, false)
                        if (protectedLayout && image == null) throw SaveFailure()
                        // No game save has been created yet. Do not persist an erased chip.
                        if (protectedLayout && profile.empty(image!!) &&
                            (last.isEmpty() || profile.empty(last))) return null
                        return image
                    }
                    fun flush(force: Boolean = false) {
                        last = writer.flush(battery(), force)
                    }
                    val leave = LeaveSave(saveOnLeave) {
                        slots.save(AUTO_SLOT, requireNotNull(Engine.dump(h, true)))
                        occupied = occupied + AUTO_SLOT
                    }
                    fun checkBackground() {
                        if (!saveOnLeave) return
                        try {
                            leave.visibility(!lifecycle.currentStateFlow.value.isAtLeast(Lifecycle.State.STARTED))
                        } catch (_: Exception) {
                            msg = "自动快存失败，请检查目录权限和可用空间"
                        }
                    }
                    try {
                        if (link != null) {
                            if (last.isNotEmpty()) folder.writeState("$base.before-link.sav", last)
                            msg = "正在连接…"
                            if (!upgraded) link.snapshots = slots::recent
                            if (link.host) link.roomPayload = gamePayload(name, bytes, folder,
                                if (link.online && !link.shareSaves) SendKind.ROM else SendKind.BOTH)
                            link.start(bytes, last) {
                                roomCode = it.substringAfter('\n', "")
                                msg = it
                            }
                            ensureActive()
                        }
                        speaker =
                            runCatching {
                                    AudioTrack.Builder()
                                        .setAudioFormat(
                                            AudioFormat.Builder()
                                                .setSampleRate(48000)
                                                .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                                                .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                                                .build()
                                        )
                                        .setBufferSizeInBytes(32768)
                                        .build()
                                }
                                .getOrNull()
                        val output = speaker?.let { GbaSpeaker(it) }
                        if (link == null) tools.attach(h)
                        val pcm = ShortArray(4096)
                        val frame = IntArray(38400)
                        val filterFrames=com.jdjy.feedback.FilterFrames()
                        prefs.edit()
                            .putString("lastRomUri", file.toString())
                            .putString("lastRomTitle", title)
                            .putInt("gbaActiveSlot", slot)
                            .apply {
                                if (link == null && prefs.getBoolean(CONTINUE_KEY, false))
                                    putString(ACTIVE_ROM, file.toString())
                            }
                            .apply()
                        var phase = 0
                        ready = true
                        msg = if (upgraded) com.jdjy.feedback.DIARY_UPGRADE_HINT
                        else if (link != null && link.resumedSlot != 0) "联机已读取槽位 ${link.resumedSlot}"
                        else if (resumed?.second == AUTO_SLOT) "已自动读取 · 离开时的进度"
                        else if (resumed != null && resumed.second > 0) "已自动读取 · 槽位 ${resumed.second}"
                        else if (migration.isFailure) "即时存档扫描失败，请检查目录写入权限"
                        else if (autoRead && occupied.isNotEmpty()) "没有可用的即时存档，已正常启动游戏"
                        else ""
                        // Let Compose lay out the deck before starting the emulation and audio clocks.
                        if (link == null && lifecycle.currentStateFlow.value.isAtLeast(Lifecycle.State.RESUMED)) {
                            display.awaitFirstDraw()
                        }
                        var next = System.nanoTime()
                        var saved = SystemClock.elapsedRealtime()
                        suspend fun share(choice: RecordingChoice, clip: Pair<String, Uri>?) {
                            sharing = true
                            try {
                                output?.reset()
                                val chooser = if (choice == RecordingChoice.VIDEO) {
                                    val (filename, uri) = requireNotNull(clip)
                                    shareFile(uri, filename, "video/mp4", "分享视频")
                                } else {
                                    writer.flush(null) // Wait for pending disk I/O without taking a new snapshot.
                                    buildGameShare(ctx, folder, name, file)
                                }
                                withContext(Dispatchers.Main.immediate) {
                                    if (lifecycle.currentStateFlow.value.isAtLeast(Lifecycle.State.RESUMED))
                                        ctx.startActivity(chooser)
                                    else msg = "分享已中断，请回到游戏后重试"
                                }
                            } catch (e: CancellationException) {
                                throw e
                            } catch (e: Exception) {
                                msg = "分享失败，请检查目录权限和可用空间"
                            } finally {
                                sharing = false
                                next = System.nanoTime()
                            }
                        }
                        suspend fun stopAndOfferShare(atLimit: Boolean = false) {
                            output?.reset()
                            if (video == null) return
                            val clip = try {
                                exportRecording() ?: return
                            } catch (e: Exception) {
                                msg = "录像导出失败，请检查目录权限和可用空间"
                                return
                            }
                            msg = if (atLimit) "已录满 2 小时，MP4 已自动保存" else "MP4 已保存到游戏同名文件夹"
                            val reply = CompletableDeferred<RecordingChoice>()
                            prompt = reply
                            val choice = try {
                                while (saveOnLeave && !reply.isCompleted) {
                                    checkBackground()
                                    delay(100)
                                }
                                reply.await()
                            } finally { prompt = null }
                            if (choice != RecordingChoice.CANCEL) share(choice, clip)
                            next = System.nanoTime()
                        }
                        fun inactive() = cast.link == null && (!background || video != null) &&
                            !lifecycle.currentStateFlow.value.isAtLeast(Lifecycle.State.RESUMED)
                        while (isActive) {
                            checkBackground()
                            if (link == null && sharing) {
                                share(RecordingChoice.ZIP, null)
                                continue
                            }
                            val request = command.getAndSet(0)
                            if (link != null) {
                                val movie = linkMovie
                                if (movie != null) {
                                    recordedSeconds = movie.seconds
                                    if (request == 6) {
                                        movie.stop()
                                        msg = "正在保存联机录像…"
                                    }
                                    movie.result?.let {
                                        msg = it
                                        recording = false
                                        linkMovie = null
                                    }
                                } else if (request == 8 || request == 9) {
                                    try {
                                        check(lifecycle.currentStateFlow.value.isAtLeast(Lifecycle.State.RESUMED))
                                        val capture = if (fullScreen) withContext(Dispatchers.Main.immediate) {
                                            WindowFrames(activity.window, stretch, if (activity.window.decorView.height > activity.window.decorView.width) portraitZoom else landscapeZoom)
                                        } else null
                                        linkMovie = LinkMovie(ctx, folder, base, request == 8, capture, showInputs)
                                        recordedSeconds = 0
                                        recording = true
                                        pause = false
                                    } catch (e: CancellationException) { throw e }
                                    catch (_: Exception) { msg = "无法启动联机录像" }
                                }
                            }
                            val cmd = if (link == null) request else 0
                            val elapsed = video?.elapsedNanos() ?: 0L
                            val atLimit = elapsed >= recordingLimitNanos
                            if (video != null) recordedSeconds = (elapsed / 1_000_000_000L).toInt()
                            if (atLimit || cmd == 7 || cmd == 6) {
                                if (cmd == 7) {
                                    try {
                                        leave.save()
                                        flush()
                                        msg = if (saveOnLeave) "已自动快存" else "游戏内存档保存在游戏同名文件夹"
                                    } catch (_: Exception) {
                                        msg = "保存失败，请检查目录权限和可用空间"
                                        withContext(Dispatchers.Main.immediate) {
                                            android.widget.Toast.makeText(ctx, com.jdjy.feedback.uiText(msg), android.widget.Toast.LENGTH_LONG).show()
                                        }
                                    }
                                }
                                stopAndOfferShare(atLimit)
                                if (cmd == 7) {
                                    prefs.edit().remove(ACTIVE_ROM).apply()
                                    ready = false
                                    confirm = false
                                    rom = null
                                    break
                                }
                                continue
                            }
                            val number = if (cmd == 10) AUTO_SLOT else slot
                            if (cmd != 0)
                                msg =
                                    when (cmd) {
                                        1 -> runCatching {
                                            slots.save(number, requireNotNull(Engine.dump(h, true)))
                                            occupied = occupied + number
                                            "已保存 · 槽位 $number"
                                        }.getOrDefault("即时存档失败，请检查游戏目录和可用空间")
                                        2, 10 -> runCatching {
                                            val state = slots.read(number)
                                            if (state == null) {
                                                occupied = occupied - number
                                                "槽位为空"
                                            } else {
                                                occupied = occupied + number
                                                filterFrames.reset()
                                                val copy = profile.recoverState(h, state)
                                                if (copy != null) {
                                                    SaveBackup.backup(folder, "$base.slot-$number", state)
                                                    flush()
                                                }
                                                if (Engine.restore(h, copy ?: state)) {
                                                    output?.reset()
                                                    tools.history.clear()
                                                    tools.matches = null
                                                    leave.changed()
                                                    if (copy != null) "已备份旧即时档并按 Flash 读取，请在游戏内写日记"
                                                    else if (number == AUTO_SLOT) "已读取 · 离开时的进度" else "已读取 · 槽位 $number"
                                                }
                                                else "即时存档不兼容"
                                            }
                                        }.getOrDefault("即时存档读取失败")
                                        4 -> runCatching {
                                            flush()
                                            val result = importLibrarySav(ctx, Cartridge(file, name, bytes.size.toLong()), importing!!)
                                            importedSave = true
                                            result
                                        }.getOrDefault("导入失败，请检查 .sav 文件")
                                        5 -> runCatching {
                                            writer.flush(null)
                                            exportBatteryFile(ctx, folder, requireNotNull(importing))
                                            "已导出 .sav"
                                        }.getOrDefault("没有可导出的存档或写入失败")
                                        8, 9 -> {
                                            runCatching {
                                                check(video == null)
                                                if (cmd == 8) {
                                                    check(ctx.checkSelfPermission(microphone) ==
                                                        android.content.pm.PackageManager.PERMISSION_GRANTED)
                                                }
                                                // Capture before advancing the first recorded frame.
                                                recordingStart = folder.saveRecordingStart(
                                                    base, requireNotNull(Engine.dump(h, true))
                                                )
                                                check(lifecycle.currentStateFlow.value.isAtLeast(Lifecycle.State.RESUMED))
                                                val capture = if (fullScreen) withContext(Dispatchers.Main.immediate) {
                                                    WindowFrames(activity.window, stretch, if (activity.window.decorView.height > activity.window.decorView.width) portraitZoom else landscapeZoom)
                                                } else null
                                                video = GameVideo(
                                                    File.createTempFile("gba-", ".mp4", ctx.cacheDir),
                                                    cmd == 8, capture, showInputs,
                                                )
                                                recordedSeconds = 0
                                                recording = true
                                                pause = false
                                                next = System.nanoTime()
                                                if (fullScreen) ""
                                                else if (cmd == 8) "正在录制游戏原声和麦克风" else "正在录制 · 仅游戏原声"
                                            }.getOrElse {
                                                val checkpointFailed = recordingStart == null
                                                recordingStart?.let(folder::discardStart)
                                                recordingStart = null
                                                if (checkpointFailed) "无法保存录像起点，请检查目录权限和可用空间"
                                                else if (cmd == 8) "麦克风录制启动失败，请检查权限或取消勾选录制麦克风"
                                                else "无法启动 MP4 编码器"
                                            }
                                        }
                                        else -> {
                                            filterFrames.reset()
                                            Engine.restore(h, null)
                                            output?.reset()
                                            tools.history.clear()
                                            tools.matches = null
                                            leave.changed()
                                            "游戏已复位"
                                        }
                                    }
                            if (importedSave) {
                                prefs.edit().remove(ACTIVE_ROM).apply()
                                ready = false
                                confirm = false
                                rom = null
                                break
                            }
                            if (
                                link == null && (choosingAudio || pause || inactive())
                            ) {
                                output?.reset()
                                video?.pause()
                                tools.macros.track.stop()
                                flush()
                                do {
                                    tools.process(h)
                                    if (tools.restored) {
                                        filterFrames.reset()
                                        tools.restored = false
                                        leave.changed()
                                    }
                                    if (tools.modified) {
                                        leave.changed()
                                        tools.modified = false
                                    }
                                    checkBackground()
                                    delay(100)
                                } while (
                                    command.get() == 0 &&
                                        (choosingAudio || pause || inactive())
                                )
                                next = System.nanoTime()
                                continue
                            }
                            video?.resume()
                            val multiplier = if (heldSpeed) maxOf(speed, 2) else speed
                            val touch = keys.get()
                            val physical = hardware.get()
                            val mask = if (phase++ % 4 < 2) (touch ushr 10) or ((physical ushr 16) and 3) else 0
                            val foreground = lifecycle.currentStateFlow.value.isAtLeast(Lifecycle.State.RESUMED)
                            if (!foreground || pause) {
                                keys.set(0)
                                hardware.set(0)
                            }
                            val input = (touch and 1023) or (physical and 1023) or mask
                            val peer = cast.link
                            val buttons = if (peer != null) peer.buttons() and 1023
                            else if (pause || !foreground || sharing || choosingAudio) {
                                tools.macros.track.stop()
                                0
                            } else if (link == null) tools.macros.track.sample(input or pad.sequences.sample()) else input
                            val n = if (link != null) link.frame(buttons, frame, pcm) else
                                Engine.frame(h, buttons, multiplier, frame, pcm)
                            if (link == null && tools.rewind && foreground)
                                tools.history.tick(this, frame) { Engine.dump(h, true) }
                            leave.changed()
                            if (feedback.available && feedback.game) {
                                feedback.frame(foreground && !pause && !sharing && !choosingAudio &&
                                    (link?.rumble() ?: Engine.rumble(h)))
                            }
                            if (link != null && link.roomNumber.isNotEmpty() && link.roomNumber != roomCode) {
                                roomCode = link.roomNumber
                                msg = "房间 $roomCode" + if (link.password.isEmpty()) " · 开放" else " · 密码 " + link.password
                            }
                            linkMovie?.submit(frame, buttons, touch ushr 10, fit, foreground, pcm, n)
                            val mode = filter
                            val pixels=filterFrames.render(frame,240,160,mode)
                            video?.let { active ->
                                active.observe(buttons, touch ushr 10)
                                try {
                                    active.append(pixels, fit, pcm, n, mode)
                                } catch (e: Exception) {
                                    active.close()
                                    recordingStart?.let(folder::discardStart)
                                    recordingStart = null
                                    video = null
                                    recording = false
                                    msg = "录制中断，请检查编码器和剩余空间"
                                }
                            }
                            if (peer != null) {
                                peer.video(frame,240,160)
                                peer.audio(pcm,n)
                            }
                            if (!mute && foreground && peer==null) output?.write(pcm, n)
                            else output?.reset()
                            if (foreground) display.submit(pixels, filterFrames.scale)
                            val periodic = SystemClock.elapsedRealtime() - saved > 2000
                            val due = if (link == null) Engine.batteryDue(h, periodic) else periodic
                            if (due) {
                                writer.offer {
                                    val next = battery()
                                    // An intermediate sector is not a completed game save. Retry after settling.
                                    if (protectedLayout && next != null && !profile.complete(next)) null else next
                                }
                                saved = SystemClock.elapsedRealtime()
                            }
                            next += 16742706L
                            if (link == null && video == null && next > System.nanoTime())
                                next -= output?.refillNanos() ?: 0L
                            val wait = next - System.nanoTime()
                            if (wait > 0) delay(wait / 1000000)
                            else if (wait < -50000000L) next = System.nanoTime()
                        }
                    } finally {
                        try {
                            if (link == null && h != 0L) connection?.takeIf { it.activity != 0 }?.let {
                                it.handoff = Engine.dump(h, true)
                            }
                            try {
                                if (!importedSave && !isActive && connection == null && !activity.isChangingConfigurations)
                                    leave.save()
                            } finally {
                                if (!importedSave) flush()
                            }
                        } finally {
                            if (video != null) msg = finishRecording()
                            speaker?.release()
                            if (link != null) {
                                link.release()
                                recording = false
                                try { linkMovie?.finish() } finally { ctx.stopService(service) }
                            } else {
                                tools.history.clear()
                                tools.matches = null
                                tools.macros.track.stop()
                                Engine.close(h)
                            }
                        }
                    }
                }
            }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Throwable) {
            ensureActive()
            prefs.edit().remove(ACTIVE_ROM).apply()
            msg = if (e is SaveFailure) e.message.orEmpty()
            else if (link == null) "请检查游戏、同名文件夹中的 .sav、目录写入权限和可用空间"
            else when (e) {
                is javax.net.ssl.SSLException -> "在线服务器验证失败，请检查网络和系统时间"
                is java.net.SocketTimeoutException -> "联机超时，请检查网络或重新建房"
                is java.net.SocketException, is EOFException -> "连接中断，请确认对方在线和房间地址正确"
                is IllegalStateException, is IllegalArgumentException -> e.message ?: "联机失败"
                else -> "联机失败，请检查网络、存档和目录读写权限"
            }
            connection = null
            pause = false
            disconnect = false
            ready = false
            rom = null
        }
    }
    if (rom == null) {
        if (tv) {
            TvLibrary(msg, exit, ::launch)
            return
        }
        GameLibrary(msg, exit, incoming, consume, join = { uri, room ->
            address = room.substringBefore('#')
            guestPass = room.substringAfter('#', "")
            onlineRoom = onlineNumber.matches(address)
            beginLink(false)
            if (connection != null) {
                consume()
                launch(uri)
            }
        }, hostGame = { uri, kind, quick ->
            consume()
            launch(uri)
            pause = true
            setupRoom(kind)
            if (quick) {
                wirelessRoom = false
                beginLink(true)
            }
        }) { consume(); launch(it) }
        return
    }
    val tablet = androidx.compose.ui.platform.LocalConfiguration.current.smallestScreenWidthDp >= 600
    var manualRotation by remember { mutableStateOf(false) }
    GameViewport(if (tv) false else if (tablet && !manualRotation) null else portrait)
    BackHandler {
        when {
            !pause && tools.macros.track.capturing && (hideKeys || "按键宏" in deckOptions.hidden) -> {
                tools.macros.track.stop()
                tools.tool="按键宏"
                pause=true
            }
            connection != null && !ready -> endLink()
            adjustingStrength -> adjustingStrength = false
            choosingFilter -> choosingFilter = false
            configure -> configure = false
            editing -> editing = false
            confirm -> confirm = false
            saves -> saves = false
            ready -> pause = !pause
            else -> {
                session++
                msg = ""
                rom = null
            }
        }
    }
    LaunchedEffect(msg) {
        if (msg.isNotEmpty() && ready) {
            delay(2000)
            msg = ""
        }
    }
    BoxWithConstraints(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
        val windowPortrait = maxHeight > maxWidth
        val zoom = if (windowPortrait) portraitZoom else landscapeZoom
        val displayStretch = !tv && stretch && capture != true
        val placement = rememberScreenPlacement(if (tv) "tv" else "gba", windowPortrait)
        if (tv && immersive) Box(Modifier.fillMaxSize().background(Color.Black))
        else ConsoleShell()
        if (tv && !immersive && ready && !pause) {
            Label("S O D A    •    G B A", 12, palette.trim, true,
                Modifier.align(Alignment.BottomCenter).padding(bottom = maxHeight * .012f))
        }
        if (!ready) {
            Row(Modifier.fillMaxSize().safeDrawingPadding().padding(12.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(16.dp, Alignment.CenterHorizontally)) {
                if (connection?.host == true && roomCode.isNotEmpty()) {
                    val qr = remember(roomCode) {
                        val bits = com.google.zxing.qrcode.QRCodeWriter().encode(
                            (if (connection?.online == true) onlineScheme else "litegba-link://") + roomCode + connection?.offer.orEmpty(), com.google.zxing.BarcodeFormat.QR_CODE, 480, 480)
                        val colors = IntArray(480 * 480) { if (bits[it % 480, it / 480]) -16777216 else -1 }
                        Bitmap.createBitmap(colors, 480, 480, Bitmap.Config.ARGB_8888).asImageBitmap()
                    }
                    Image(qr, "扫码加入房间", Modifier.size((this@BoxWithConstraints.maxHeight * .72f).coerceAtMost(250.dp)))
                }
                Column(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Label(msg, m = Modifier.background(panel, RoundedCornerShape(10.dp)).padding(10.dp))
                    connection?.takeIf { it.host && it.online && it.password.isNotEmpty() }?.let {
                        Label("房间密码  " + it.password, 21, ink, true)
                    }
                    connection?.takeIf { it.online && it.host }?.let { RoomActions(it, false) {} }
                    if (connection != null) ConsoleAction("取消联机") { endLink() }
                }
            }
            return@BoxWithConstraints
        }
        val gameFocus = remember { FocusRequester() }
        LaunchedEffect(pause, choosingAudio, prompt, sharing) {
            if (!pause && !choosingAudio && prompt == null && !sharing) gameFocus.requestFocus()
        }
        if (!pause || editing || maxHeight > maxWidth)
            GameDisplay(tv || fit, Modifier.focusRequester(gameFocus).focusable()
                .then(if (tv && !immersive) Modifier.padding(vertical = maxHeight * .07f) else Modifier),
                stretch = displayStretch, zoom = zoom, placement = placement, framed = !(tv && immersive), smooth = com.jdjy.feedback.DisplayFilters.smooth(filter)) { display.draw() }
        fun toggleMenu() {
            if (pause) {
                configure = false
                adjustingStrength = false
                choosingFilter = false
                saves = false
                confirm = false
            }
            pause = !pause
        }
        fun toggleOrientation() {
            if (recording) {
                msg = "请先停止录制再切换方向"
                return
            }
            keys.set(0)
            manualRotation = true
            portrait = !windowPortrait
            prefs.edit().putBoolean("portrait", portrait).apply()
        }
        val controlsEnabled = !deckOptions.opened && !choosingAudio && prompt == null && !sharing
        if (controlsEnabled && !pause && !configure && !editing && tools.tool.isEmpty()) {
            GameKeys(activity, hardware, pad, connection==null) { key, down ->
                if (connection != null && key != "菜单") return@GameKeys
                if (key == "倍速") heldSpeed = down
                if (down)
                    when (key) {
                        "菜单" -> toggleMenu()
                        "切换槽位" -> {
                            slot = com.jdjy.feedback.nextSlot(slot)
                            prefs.edit().putInt("gbaActiveSlot",slot).apply()
                            msg = "即时存档 · 槽位 $slot"
                        }
                        "锁定" -> speed = if (speed == 1) 2 else 1
                        "快存" -> command.set(1)
                        "快读" -> command.set(2)
                    }
            }
        }
        val track = tools.macros.track
        val showMacros = !hideKeys && "按键宏" !in deckOptions.hidden
        val dock = if (showMacros && ready && connection == null && maxHeight > maxWidth &&
            (track.capturing || track.playing >= 0 || track.items.any { it.visible })) {
            val w = constraints.maxWidth
            val h = constraints.maxHeight
            val hinge = hingeY(w, h)
            macroDock(hinge, hingeRadius * minOf(w.toFloat(), hinge) / 100f, h, androidx.compose.ui.platform.LocalDensity.current.density)
        } else null
        val stripHint = com.jdjy.feedback.gameStripHint(msg, windowPortrait, capture != null)
        if (!tv) GameDeck(
            keys,
            if (heldSpeed) maxOf(speed, 2) else speed,
            slot,
            editing,
            fit,
            controlsEnabled && (!pause || editing),
            pause,
            recording,
            recordedSeconds,
            feedback = feedback,
            stripHint = stripHint,
            dockBottom = dock?.bottom ?: 0f,
            flat = flat,
            portrait = maxHeight > maxWidth,
            stretch = displayStretch, zoom = zoom, placement = placement,
            hideKeys = hideKeys,
            autoHide = autoHide && lifecycle.currentStateFlow.collectAsState().value.isAtLeast(Lifecycle.State.RESUMED),
        ) { action ->
            if (connection != null && action !in listOf("菜单", "横竖屏", "完成", "录制", "滤镜")) {
                msg = "联机时仅支持原速，存档请使用游戏内保存"
                return@GameDeck
            }
            when (action) {
                "菜单" -> toggleMenu()
                "切换槽位" -> {
                    slot = com.jdjy.feedback.nextSlot(slot)
                    prefs.edit().putInt("gbaActiveSlot", slot).apply()
                    msg = "即时存档 · 槽位 $slot"
                }
                "快存" -> command.set(1)
                "快读" -> command.set(2)
                "滤镜" -> {
                    selectFilter((filter + 1) % filters.size)
                    msg = "滤镜 · " + filters[filter]
                }
                "横竖屏" -> toggleOrientation()
                "录制" -> toggleRecording()
                "倍速" -> speed = if (speed == 8) 1 else speed * 2
                "完成" -> editing = false
            }
        }
        if (ready && connection == null) {
            fun finishMacro() {
                tools.tool = "按键宏"
                pause = true
            }
            LaunchedEffect(track.draft) {
                if (track.draft != null) finishMacro()
            }
            if (showMacros && !pause && !editing && controlsEnabled && (track.items.isNotEmpty() || track.capturing))
                MacroOverlay(tools.macros, dock, placement.snap, ::finishMacro)
            if (pause && tools.tool.isNotEmpty()) {
                ConsoleDialog(onDismissRequest = { tools.tool = ""; tools.notice = "" }, scrollContent = false) {
                    GbaToolPanel(tools, title, play = {
                        tools.tool = ""
                        tools.notice = ""
                        toggleMenu()
                    }, restore = { handle, state -> Engine.restore(handle, state) },
                        dump = { handle -> Engine.dump(handle, true) })
                }
            }
        }
        connection?.takeIf { it.online && it.host && !pause }?.let { room ->
            val count = room.members.value.people.count { it.ticket != 0 }
            if (count > 0) Box(Modifier.align(Alignment.TopCenter).padding(top = 6.dp)) {
                ConsoleAction("联机邀请 · $count", true) { menuPage = 1; pause = true }
            }
        }
        if (configure && pause) com.jdjy.controller.MappingDialog(pad, { configure=false }) {
            configure=false
            tools.tool="按键宏"
        }
        if (tv && pause && !configure && tools.tool.isEmpty()) {
            TvPause(filter,::selectFilter,immersive, slot, { configure = true }, { slot = it; prefs.edit().putInt("gbaActiveSlot", it).apply() }, {
                immersive = !immersive
                prefs.edit().putBoolean("tvImmersive", immersive).apply()
                pause = false
            }) { cmd ->
                if (cmd != 0) command.set(cmd)
                if (cmd != 7) pause = false
            }
        }
        if (!tv && pause && !editing && !configure) {
            val connected = connection != null
            val pages = when {
                connection?.online == true -> listOf("游戏", "房间成员")
                connected -> listOf("游戏")
                else -> listOf("游戏", "联机与直播", "存档", "设置")
            }
            val page = if (saves && !connected) 2 else menuPage.coerceIn(pages.indices)
            @Composable
            fun DisplayOptions() {
                Label("显示与按键", 14, sub)
                Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.spacedBy(8.dp)){
                    MenuTile("全局遮罩"){deckOptions.show(true)}
                    MenuTile("辅助按键"){deckOptions.show(false)}
                }
                SettingRows(
                    {
                        MenuAction(if (windowPortrait) "竖屏 · 切换横屏" else "横屏 · 切换竖屏", windowPortrait) {
                            toggleOrientation()
                        }
                    },
                    {
                        MenuAction(if (flat) "按键 · 扁平" else "按键 · 拟物", flat) {
                            flat = !flat
                            prefs.edit().putBoolean("flatKeys", flat).apply()
                        }
                    },
                )
                val bounds = lcdBounds(constraints.maxWidth, constraints.maxHeight, false)
                val limit = bounds.width / 240
                val selected = when {
                    !windowPortrait && stretch -> -2
                    !windowPortrait && fit || limit == 0 -> -1
                    else -> minOf(zoom, limit)
                }
                Label("画面缩放", 14, sub)
                ZuiWrap {
                    for (i in (if (windowPortrait) -1 else -2)..limit) {
                        if (limit == 0 && i == 0) continue
                        val name = when (i) {
                            -2 -> "无壳铺满"
                            -1 -> "等比最大"
                            0 -> "自动最大 · ${limit}×"
                            else -> "${i}×"
                        }
                        ConsoleAction(name, selected == i) {
                            if (recording) msg = "请先停止录制再切换画面比例"
                            else if (windowPortrait) {
                                portraitZoom = i
                                prefs.edit().putInt("portraitZoom", i).apply()
                            } else {
                                stretch = i == -2
                                fit = i == -1
                                landscapeZoom = i.coerceAtLeast(0)
                                prefs.edit().putInt("landscapeZoom", landscapeZoom)
                                    .putBoolean("fit", fit).putBoolean("stretch", stretch).apply()
                            }
                        }
                    }
                }
            }
            LandscapeMenu(title, pages, page, select = {
                configure = false
                adjustingStrength = false
                choosingFilter = false
                confirm = false
                saves = it == 2
                menuPage = if (saves) 0 else it
            }, covered = tools.tool.isNotEmpty() || linkDialog || disconnect || choosingAudio || prompt != null,
            resume = { toggleMenu() }, library = {
                if (connected) disconnect = true
                else command.set(7)
            }) {
                key(choosingFilter, configure, confirm, adjustingStrength) {
                    if (adjustingStrength) {
                        Label("震动强度 · " + feedback.strength + "%", 16, ink, true)
                        StrengthControl(feedback)
                        Label("0% 关闭震动，默认 50%。不支持调节振幅的设备会调整震动时长。", 14, sub)
                        SettingRows(
                            { MenuAction("恢复默认") { feedback.setLevel(50); feedback.preview() } },
                            { MenuAction("完成", true) { adjustingStrength = false } },
                        )
                    } else if (choosingFilter) {
                        Label("选择画面滤镜", 14, sub)
                        ZuiWrap {
                            filters.forEachIndexed { index, label ->
                                ConsoleAction(label, filter == index) {
                                    selectFilter(index)
                                    msg = "滤镜 · " + label
                                    choosingFilter = false
                                    pause = false
                                }
                            }
                        }
                        ConsoleAction("返回菜单") { choosingFilter = false }
                    } else if (connected && page == 1) {
                        connection?.takeIf { it.host && it.online }?.let {
                            Label("房间 " + it.roomNumber + if (it.password.isEmpty()) " · 开放" else " · 密码 " + it.password, 16, ink, true)
                        }
                        connection?.takeIf { it.online }?.let { RoomActions(it, true) { pause = false } }
                    } else if (connected) {
                        DisplayOptions()
                        Label("菜单和后台不会暂停游戏，请在游戏内保存。", 14, sub)
                        ActionList {
                            MenuAction(if (mute) "开启声音" else "静音") { mute = !mute }
                            MenuAction("滤镜 · " + filters[filter]) { choosingFilter = true }
                            MenuAction(if (recording) "停止录制" else "录制与分享", recording) {
                                toggleRecording()
                                pause = false
                            }
                        }
                    } else if (saves) {
                        Label("自动存档", 14, sub)
                        if (AUTO_SLOT in occupied) MenuAction("读取自动快存") { command.set(10) }
                        else Label("自动存档位为空", 14, sub)
                        Label("手动存档 · ● 已使用", 14, sub)
                        ZuiWrap {
                            for (i in 1..com.jdjy.feedback.SLOT_COUNT) ConsoleAction(
                                i.toString() +
                                    if (i in occupied)
                                        " ●"
                                    else "",
                                slot == i,
                            ) {
                                slot = i
                                prefs.edit().putInt("gbaActiveSlot", i).apply()
                            }
                        }
                        ActionList {
                            MenuAction("保存") { command.set(1) }
                            MenuAction("读取") { command.set(2) }
                            MenuAction("导入 .sav") { savePicker.launch(arrayOf("*/*")) }
                            MenuAction("导出 .sav") { exporter.launch(title + ".sav") }
                        }
                        if (confirm) {
                            Label("导入后返回游戏库，下次启动时再读取存档。", 14, accent)
                            ZuiWrap {
                                ConsoleAction("确认导入") {
                                    command.set(4)
                                    confirm = false
                                }
                                ConsoleAction("取消") { confirm = false }
                            }
                        }
                    } else if (page == 1) {
                        Label("联机与直播", 14, sub)
                        ActionList {
                            MenuAction("我要直播") { setupRoom(16) }
                            MenuAction("边玩边等") { setupRoom(32) }
                            MenuAction("创建联机房") { setupRoom(0) }
                            MenuAction("加入房间") { setupRoom(-2) }
                            MenuAction("局域网开房") { setupRoom(-1) }
                        }
                    } else if (page == 3) {
                        DisplayOptions()
                        AppearanceSelector()
                        Label("游戏设置", 14, sub)
                        SettingRows(
                            {
                                MenuAction(if (background) "后台运行 · 开" else "后台运行 · 关", background) {
                                    background = !background
                                    prefs.edit().putBoolean("gameBackground", background).apply()
                                }
                            },
                            {
                                MenuAction("布局") { editing = true }
                            },
                            {
                                MenuAction(if (hideKeys) "显示全部触控" else "隐藏全部触控", hideKeys) {
                                    deckOptions.toggleAll()
                                    keys.set(0)
                                }
                            },
                            {
                                MenuAction("1 分钟自动隐藏 · " + if (autoHide) "开" else "关", autoHide) {
                                    autoHide = !autoHide
                                    prefs.edit().putBoolean("autoHideGameKeys", autoHide).apply()
                                }
                            },
                            {
                                MenuAction("手柄映射") { configure = true }
                            },
                            {
                                MenuAction(if (mute) "开启声音" else "静音") {
                                    mute = !mute
                                    prefs.edit().putBoolean("mute", mute).apply()
                                }
                            },
                            {
                                MenuAction("滤镜 · " + filters[filter]) { choosingFilter = true }
                            },
                            {
                                MenuAction("震动强度 · " + feedback.strength + "%", adjustingStrength) {
                                    adjustingStrength = !adjustingStrength
                                }
                            },
                            {
                                MenuAction("游戏原生震动 · " + if (feedback.game) "开" else "关", feedback.game) {
                                    feedback.toggleGame()
                                }
                            },
                            {
                                MenuAction("虚拟按键震动 · " + if (feedback.keys) "开" else "关", feedback.keys) {
                                    feedback.toggleKeys()
                                }
                            },
                        )
                        if (!feedback.available) Label("设备不支持震动", 14, sub)
                    } else {
                        Label("游戏倍速", 14, sub)
                        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            listOf(1, 2, 4, 8).forEach {
                                MenuTile(it.toString() + "×", speed == it) { speed = it }
                            }
                        }
                        MenuAction("滤镜 · " + filters[filter]) { choosingFilter = true }
                        if (!recording && connection==null) MenuAction(if(cast.waiting)"正在连接…" else "扫码串流", onClick=castAction)
                        MenuAction("调整布局") { editing = true }
                        MenuAction("全局遮罩") { deckOptions.show(true) }
                        MenuAction("辅助按键") { deckOptions.show(false) }
                        if(track.capturing) MenuAction("停止录制宏") {
                            track.stop()
                            tools.tool="按键宏"
                        }
                        MenuAction("金手指", tools.codes.any { it.on }) { tools.tool = "金手指" }
                        MenuAction("游戏倒带", tools.rewind) {
                            if (recording) msg = "请先停止录像再倒带" else tools.tool = "游戏倒带"
                        }
                        MenuAction("按键宏") { tools.tool = "按键宏" }
                        MenuAction(if (recording) "停止录制" else "录制与分享", recording) { toggleRecording() }
                        MenuAction(if (mute) "开启声音" else "静音") {
                            mute = !mute
                            prefs.edit().putBoolean("mute", mute).apply()
                        }
                        MenuAction("复位") {
                            command.set(3)
                            pause = false
                        }
                    }
                }
            }
        }
        if (linkDialog && ready) ConsoleDialog(
            onDismissRequest = { linkDialog = false },
            scrollContent = false,
        ) {
            Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState())) {
                Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(14.dp)) {
                    val solo = onlineRoom && !joining && roomKind == 16
                    val heading = when {
                        joining -> "加入房间"
                        solo -> "我要直播"
                        !onlineRoom -> "局域网开房"
                        roomKind == 32 -> "边玩边等"
                        else -> "创建联机房"
                    }
                    Label("$heading · $title", 17, ink, true)
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(16.dp)) {
                        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                            if (joining) {
                                ZuiWrap {
                                    ConsoleAction("局域网", !onlineRoom) { onlineRoom = false; address = ""; scanHint = "" }
                                    ConsoleAction("在线联机", onlineRoom) { onlineRoom = true; address = ""; scanHint = "" }
                                }
                                MenuAction("扫码加入") {
                                        scanHint = ""
                                        if (ctx.checkSelfPermission(android.Manifest.permission.CAMERA) ==
                                            android.content.pm.PackageManager.PERMISSION_GRANTED) scanRoom()
                                        else camera.launch(android.Manifest.permission.CAMERA)
                                }
                                ZuiInput(address, { address = if (onlineRoom) it.filter { c -> c in '0'..'9' }.take(9) else it.take(48) }, Modifier.fillMaxWidth(), placeholder = if (onlineRoom) "9 位在线房间号" else "IP:端口:房间码")
                                if (onlineRoom) ZuiInput(guestPass, { guestPass = it.filter { c -> c in '0'..'9' }.take(4) },
                                    Modifier.fillMaxWidth(), placeholder = com.jdjy.feedback.uiText("四位密码 · 无锁留空"))
                            } else {
                                if (onlineRoom) {
                                    ZuiInput(publicTitle, { publicTitle = it.replace("\n", "").replace("\r", "").take(24) },
                                        Modifier.fillMaxWidth(), placeholder = if (solo) "直播标题 · 默认游戏名" else "房间标题 · 默认游戏名")
                                    GameCheckBox("随机四位密码", lockRoom) { lockRoom = it }
                                }
                                if (!solo) ZuiWrap {
                                    ConsoleAction("通信电缆", !wirelessRoom) { wirelessRoom = false }
                                    ConsoleAction("无线 RFU", wirelessRoom) { wirelessRoom = true }
                                }
                            }
                        }
                        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                            Label(when {
                                joining -> "请确认游戏版本一致，仅加入可信房间。"
                                solo -> "重放会发送当前进度。无密码时任何人都能进房观看。"
                                !onlineRoom -> "扫码者可接收游戏和存档。局域网明文交换进度，仅向可信玩家展示。"
                                roomKind == 32 || replayAtStart -> "边玩边等。无密码时任何人都可进房下载游戏和已开放的存档。"
                                else -> "接受邀请后开始。进房者可下载游戏，联机时同步进度。"
                            }, 14, sub)
                            if (!joining && onlineRoom) {
                                GameCheckBox("允许 ROM 重放 · 向观众发送存档", replayAtStart) {
                                    replayAtStart = it
                                    if (it) spectators = true
                                }
                            }
                            if (!joining && onlineRoom && !solo) {
                                GameCheckBox("进入游戏后直播我的画面", spectators) {
                                    spectators = it
                                    if (!it) replayAtStart = false
                                }
                                GameCheckBox("允许下载存档", allowFiles) { allowFiles = it }
                            }
                            ZuiWrap {
                                ConsoleAction("取消") { linkDialog = false }
                                ConsoleAction(if (joining) "加入房间" else if (solo) "开始直播" else "创建房间", true) { beginLink(!joining) }
                            }
                            if (scanHint.isNotEmpty()) Label(scanHint, 14, accent)
                        }
                    }
                }
            }
        }
        if (disconnect) ConsoleDialog(onDismissRequest = { disconnect = false }) {
            Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(14.dp)) {
                Label(if (connection?.online == true && connection?.host == true) "退出将关闭房间，请先在游戏内保存。" else "确定退出？请先在游戏内保存。", 16, ink, true)
                ZuiWrap {
                    ConsoleAction("取消") { disconnect = false }
                    ConsoleAction("确认退出") { endLink() }
                }
            }
        }
        if (choosingAudio && pendingVoice == null && capture == null) {
            StartRecordingDialog(
                denied,
                fullScreen,
                { fullScreen = it; prefs.edit().putBoolean("captureWindow", it).apply() },
                showInputs,
                { showInputs = it; prefs.edit().putBoolean("captureInputs", it).apply() },
                onStart = { withVoice ->
                    if (!withVoice || ctx.checkSelfPermission(microphone) == android.content.pm.PackageManager.PERMISSION_GRANTED)
                        startRecording(withVoice)
                    else requestMic.launch(microphone)
                },
                shareZip = if (connection != null) null else ({
                    pause = false
                    msg = ""
                    sharing = true
                    cancelRecordingStart()
                }),
                screenshot = { shell ->
                    pause = false
                    msg = ""
                    capture = shell
                },
                cancel = ::cancelRecordingStart,
            )
        }
        prompt?.let { reply ->
            RecordingDialog { reply.complete(it) }
        }
        capture?.let { shell ->
            LaunchedEffect(session, shell) {
                try {
                    val file = requireNotNull(rom)
                    val base = title
                    val smooth = filter == 6
                    val image = if (shell) captureShell(activity.window)
                        else checkNotNull(display.screen?.copy(Bitmap.Config.ARGB_8888, false))
                    val chooser = withContext(Dispatchers.IO) {
                        screenshotShare(ctx, file, base, image, shell, smooth)
                    }
                    if (lifecycle.currentStateFlow.value.isAtLeast(Lifecycle.State.RESUMED))
                        ctx.startActivity(chooser)
                    else msg = "截图已保存，请回到游戏目录查看"
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Exception) {
                    msg = "截屏分享失败，请检查游戏目录权限和可用空间"
                } finally {
                    capture = null
                    cancelRecordingStart()
                }
            }
        }
        if (!windowPortrait && msg.isNotEmpty() && capture == null)
            Label(
                msg,
                14,
                ink,
                true,
                Modifier.align(if (recording) Alignment.BottomCenter else Alignment.TopCenter)
                    .padding(bottom = if (recording) maxHeight * .13f else 0.dp)
                    .background(panel, RoundedCornerShape(18.dp))
                    .padding(10.dp),
            )
        if (cast.active) com.jdjy.stream.SourcePanel(cast)
    }
}


@Composable
private fun RoomActions(room: GbaLink, playing: Boolean, resume: () -> Unit) {
    val list = room.members.value
    val me = list.people.firstOrNull { it.id == list.me } ?: return
    val phase = if (list.paired) "联机中" else if (playing) "自己玩" else "等待邀请"
    Label("${me.name} · $phase · ${list.people.size} 人", 15, ink, true)
    ActionList {
        if (playing) MenuAction(if (me.live) "停止我的直播" else "直播我的画面", me.live) {
            room.broadcast(!me.live)
        }
        if (!room.host && !list.paired) MenuAction(if (list.invited) "取消邀请" else "邀请房主联机", list.invited) {
            room.command.set(if (list.invited) 2 else 1)
        }
    }
    if (playing && me.live && !list.paired) {
        GameCheckBox("允许 ROM 重放 · 向观众发送存档", room.replay.value) { room.shareReplay(it) }
    }
    if (!list.paired) Label("接受邀请后立即联机，双方将同步当前游戏进度。", 14, sub)
    list.people.filter { it.id != me.id }.sortedByDescending { it.ticket != 0 }.forEach { p ->
        if (room.host && p.ticket != 0) ConsoleAction("接受 ${p.name} 的联机邀请", true) {
            room.command.set(p.ticket)
            resume()
        } else Label(p.name + " · " + p.status, 14, sub)
    }
}

@Composable
private fun GameViewport(portrait: Boolean?) {
    val activity = requireNotNull(androidx.activity.compose.LocalActivity.current)
    DisposableEffect(Unit) {
        val previous = activity.requestedOrientation
        val win = activity.window
        win.addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        onDispose {
            win.clearFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
            activity.requestedOrientation = previous
        }
    }
    LaunchedEffect(portrait) {
        activity.requestedOrientation = if (portrait == null) android.content.pm.ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
        else if (portrait)
            android.content.pm.ActivityInfo.SCREEN_ORIENTATION_PORTRAIT
        else android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
    }
}

@Composable
private fun GameDisplay(
    fit: Boolean,
    modifier: Modifier = Modifier,
    stretch: Boolean = false,
    zoom: Int = 0,
    placement: ScreenPlacement,
    smooth: Boolean = false,
    framed: Boolean = true,
    frame: () -> Bitmap?,
) {
    val profile=LocalDeckOptions.current.overlay
    BoxWithConstraints(modifier.fillMaxSize()) {
        val lcd=placement.place(lcdBounds(constraints.maxWidth,constraints.maxHeight,fit,stretch,zoom), constraints.maxWidth, constraints.maxHeight)
        val density=androidx.compose.ui.platform.LocalDensity.current
        if(framed && profile.allowsFrame()) Box(Modifier.absoluteOffset { lcd.topLeft }
            .size(with(density){lcd.width.toDp()},with(density){lcd.height.toDp()}).themeFrame(palette))
        Canvas(Modifier.fillMaxSize()) {
            drawRect(Color.Black, androidx.compose.ui.geometry.Offset(lcd.left.toFloat(), lcd.top.toFloat()),
                androidx.compose.ui.geometry.Size(lcd.width.toFloat(), lcd.height.toFloat()))
            frame()?.let {
                drawImage(
                    it.asImageBitmap(),
                    dstOffset = IntOffset(lcd.left, lcd.top),
                    dstSize = IntSize(lcd.width, lcd.height),
                    filterQuality = if (smooth) FilterQuality.Low else FilterQuality.None,
                )
            }
        }
        com.jdjy.overlay.ScreenOverlay(profile,listOf(lcd))
    }
}

@Composable
internal fun WatchConsole(frame: Bitmap?, ended: Boolean, mode: String, reason: String, exit: () -> Unit) {
    BackHandler(onBack = exit)
    val ctx = androidx.compose.ui.platform.LocalContext.current
    val prefs = remember { ctx.getSharedPreferences("library", 0) }
    val portrait = remember { prefs.getBoolean("portrait", true) }
    val fit = remember { prefs.getBoolean("fit", true) }
    val stretch = remember { prefs.getBoolean("stretch", false) }
    val flat = remember { prefs.getBoolean("flatKeys", false) }
    GameViewport(if (androidx.compose.ui.platform.LocalConfiguration.current.smallestScreenWidthDp >= 600) null else portrait)
    BoxWithConstraints(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
        val zoom = if (maxHeight > maxWidth) prefs.getInt("portraitZoom", -1) else prefs.getInt("landscapeZoom", 0)
        val placement = rememberScreenPlacement("gba", maxHeight > maxWidth)
        ConsoleShell()
        GameDisplay(fit, stretch = stretch, zoom = zoom, placement = placement) { frame }
        // Read-only deck. Never attach GameKeys or a running emulator to a spectator.
        GameDeck(remember { AtomicInteger() }, hideKeys = LocalDeckOptions.current.hideAll, speed = 1, slot = 1, edit = false, fit = fit,
            flat = flat, portrait = portrait, stretch = stretch, zoom = zoom, placement = placement,
            enabled = false, paused = false, recording = false, recordedSeconds = 0) {}
        if (frame == null || ended) {
            Box(Modifier.background(Color.Black.copy(alpha = .84f)).padding(12.dp)) {
                Label(if (ended) "观战已结束或人数已满" else "正在连接直播画面…", 16, Color.White)
            }
        }
        var showReason by remember(reason) { mutableStateOf(reason.isNotEmpty()) }
        LaunchedEffect(reason) {
            if (reason.isNotEmpty()) { delay(8000); showReason = false }
        }
        Column(Modifier.align(Alignment.TopCenter).safeDrawingPadding().padding(top = 4.dp),
            horizontalAlignment = Alignment.CenterHorizontally) {
            ConsoleAction(mode + "退出观看", onClick = exit)
            if (showReason && !ended) Box(Modifier.background(Color.Black.copy(alpha = .85f)).padding(8.dp)) {
                Label("已切换画面直播 · $reason", 14, Color.White)
            }
        }
    }
}
