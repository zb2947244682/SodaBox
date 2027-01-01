package com.jdjy.litebox

import android.app.Activity
import android.graphics.Bitmap
import android.net.Uri
import androidx.compose.runtime.*
import java.io.File
import java.security.MessageDigest
import java.util.concurrent.atomic.AtomicInteger
import kotlinx.coroutines.*
import kotlinx.coroutines.channels.Channel

internal enum class DsAction { EXPORT_SAV, SAVE, LOAD, RESET, EXIT, RECORD, STOP, SCREEN, SHELL, ZIP }

internal class DsSession(private val activity: Activity, val game: Cartridge) {
    private val prefs = activity.dsPrefs
    private val base = game.stem
    private lateinit var folder: GameFolder
    private lateinit var identity: ByteArray
    private var handle = 0L
    private var video: GameVideo? = null
    private val commands = Channel<DsAction>(Channel.UNLIMITED)
    private var pendingSave: ByteArray? = null
    private val pixels = IntArray(256 * 384)
    var image by mutableStateOf(Bitmap.createBitmap(256,384,Bitmap.Config.ARGB_8888))
    private val frames=com.jdjy.feedback.FilterFrames(2)
    private val videoScaler by lazy {com.jdjy.feedback.VideoScaler(512,768)}
    var frame by mutableIntStateOf(0)
    var menu by mutableStateOf("")
    var hint by mutableStateOf("正在载入游戏…")
    var ready by mutableStateOf(false)
    var busy by mutableStateOf(false)
    var foreground by mutableStateOf(true)
    var muted by mutableStateOf(prefs.getBoolean("muted", false))
    var speed by mutableIntStateOf(1)
    var rapid by mutableIntStateOf(prefs.getInt("rapid",0) and 3)
    var slot by mutableIntStateOf(1)
    var slots by mutableStateOf(emptySet<Int>())
    var seconds by mutableIntStateOf(0)
    var recording by mutableStateOf(false)
    var microphone by mutableStateOf(false)
    var recordShell by mutableStateOf(prefs.getBoolean("recordShell", false))
    var inputs by mutableStateOf(prefs.getBoolean("inputs", false))
    var filter by mutableIntStateOf(prefs.getInt("displayFilter",when(prefs.getInt("filter",0)){1->6;2->3;else->0}).coerceIn(com.jdjy.feedback.DisplayFilters.names.indices))
    val keys = AtomicInteger()
    val tools = com.jdjy.feedback.GbaTools(activity,nds=true)
    val feedback = com.jdjy.feedback.GbaFeedback(activity)
    val cast = com.jdjy.stream.StreamHost(activity as androidx.activity.ComponentActivity,"nds")
    val controls = dsControls(activity)
    val hardware = AtomicInteger()
    @Synchronized fun hardwareInput(value:Int) {
        pendingKeys = pendingKeys or (value and 4095 and hardware.get().inv())
        hardware.set(value)
    }
    val touch = AtomicInteger(-1)
    val slotTwo = prefs.getString("gba:$base", null)

    private var exportTarget: Uri? = null
    fun exportSave(destination: Uri) {
        if (busy || !ready) return
        exportTarget = destination
        request(DsAction.EXPORT_SAV)
    }

    var importAfterExit: Uri? = null
        private set

    fun importSave(source: Uri) {
        if (busy || !ready) return
        importAfterExit = source
        request(DsAction.EXIT)
    }

    fun request(action: DsAction) {
        if (busy || !ready) return
        busy = true
        menu = ""
        commands.trySend(action)
    }

    // Preserve a tap that starts and ends between two emulated frames.
    private var pendingKeys = 0
    private var pendingTouch = -1

    @Synchronized fun pointerInput(mask: Int, point: Int) {
        pendingKeys = pendingKeys or (mask and keys.get().inv())
        if (point >= 0) pendingTouch = point
        keys.set(mask)
        touch.set(point)
    }

    @Synchronized fun releaseInput() {
        pendingKeys = 0
        pendingTouch = -1
        touch.set(-1)
        keys.set(0)
        hardware.set(0)
    }

    private fun loadGame() {
        folder = activity.dsFolder(game)
        val save = folder.find("$base.sav")?.let { folder.read(it, 16 shl 20) } ?: byteArrayOf()
        val gba = slotTwo?.let { activity.input(Uri.parse(it)).limited(32 shl 20) }
        val gbaSave = if (gba == null) null else prefs.getString("gbaSave:$base", null)?.let {
            activity.input(Uri.parse(it)).limited(131088)
        }
        val romHash = activity.digest(game.uri)
        identity = if (gba == null) romHash else MessageDigest.getInstance("SHA-256").run {
            update(romHash)
            digest(gba)
        }
        val resolver = activity.contentResolver
        handle = requireNotNull(resolver.openFileDescriptor(game.uri, "r")).use {
            DsCore.open(it.fd, if (it.statSize > 0) it.statSize else game.bytes, save, gba, gbaSave)
        }
        check(handle != 0L) { "无法启动，请检查 ROM 和存档大小。" }
        tools.load(identity)
        tools.attach(handle)
        val recent = folder.dsSlots(base)
        slots = recent.mapNotNull { it.key.removeSuffix(".state").substringAfterLast('-').toIntOrNull() }.toSet()
        hint = if (gba != null) "第二卡槽已插入" else ""
        if (prefs.getBoolean("auto", true)) {
            val imported = folder.find("$base.sav.imported")?.let(folder::modified)
            for ((name, uri) in recent) {
                if (imported != null && folder.modified(uri) <= imported) continue
                val bytes = runCatching { unpackState(folder.read(uri, 32 shl 20), identity) }.getOrNull() ?: continue
                if (DsCore.restore(handle, bytes)) {
                    if(name.endsWith(".auto.state")) { hint="已自动读取";break }
                    slot = name.removeSuffix(".state").substringAfterLast('-').toInt()
                    hint = "已自动读取 · 槽位 $slot"
                    break
                }
            }
        }
    }

    private fun flush() {
        DsCore.dump(handle, false)?.let { pendingSave = it }
        pendingSave?.let {
            folder.writeState("$base.sav", it)
            pendingSave = null
        }
    }

    private fun autoSave() {
        if (!prefs.getBoolean("autoSave",false)) return
        runCatching {
            flush()
            folder.writeState("$base.auto.state", dsState(requireNotNull(DsCore.dump(handle,true)), identity))
        }.onFailure { hint="自动保存失败，请检查目录权限与空间" }
    }

    var previewRevision by mutableIntStateOf(0)
        private set
    fun previewState(n:Int)=folder.find("$base.slot-$n.state")?.let { folder.read(it,32 shl 20) }

    private fun quickSave(number: Int) {
        flush()
        val bytes = dsState(requireNotNull(DsCore.dump(handle, true)), identity)
        folder.writeState("$base.slot-$number.state", bytes)
        runCatching { com.jdjy.rapidgba.SlotPreview(activity,game.uri,number).save(bytes,pixels,256,384) }
        previewRevision++
        slots = slots + number
        hint = "已保存 · 槽位 $number"
    }

    private fun finishVideo(): android.content.Intent? {
        val encoder = video ?: return null
        video = null
        recording = false
        val output = encoder.finish()
        try {
            val name = "$base-" + dsStamp() + ".mp4"
            val saved = folder.exportMovie(activity, output, name)
            hint = "录像已保存"
            return shareFile(saved, name, "video/mp4", "分享录像")
        } finally { output.delete() }
    }

    private suspend fun action(command: DsAction) {
        when (command) {
            DsAction.EXIT -> Unit
            DsAction.EXPORT_SAV -> {
                activity.exportDsSav(game, requireNotNull(exportTarget))
                hint = "已导出 .sav"
            }
            DsAction.SAVE -> quickSave(slot)
            DsAction.LOAD -> {
                tools.history.clear();tools.matches=null
                val uri = folder.find("$base.slot-$slot.state")
                if (uri == null) hint = "槽位 $slot 为空"
                else {
                    val data = unpackState(folder.read(uri, 32 shl 20), identity)
                    check(DsCore.restore(handle, data))
                    hint = "已读取 · 槽位 $slot"
                }
            }
            DsAction.RESET -> {
                tools.history.clear();tools.matches=null
                flush()
                DsCore.restore(handle, null)
                hint = "游戏已复位"
            }
            DsAction.RECORD -> {
                val window = if (recordShell) withContext(Dispatchers.Main) { WindowFrames(activity.window) } else null
                video = GameVideo(File.createTempFile("nds", ".mp4", activity.cacheDir), microphone, window, inputs, true,androidx.compose.ui.unit.IntSize(512,768))
                seconds = 0
                recording = true
            }
            DsAction.STOP -> finishVideo()?.let { intent ->
                withContext(Dispatchers.Main) {
                    if (!activity.isFinishing && !activity.isDestroyed) activity.startActivity(intent)
                }
            }
            DsAction.ZIP, DsAction.SCREEN, DsAction.SHELL -> {
                val intent = if (command == DsAction.ZIP) {
                    finishVideo()
                    activity.dsZip(game)
                } else {
                    val bitmap = if (command == DsAction.SHELL) withContext(Dispatchers.Main) {
                        captureShell(activity.window)
                    } else Bitmap.createScaledBitmap(image, 1024, 1536, com.jdjy.feedback.DisplayFilters.smooth(filter))
                    val tmp = File.createTempFile("nds", ".png", activity.cacheDir)
                    try {
                        tmp.outputStream().use { check(bitmap.compress(Bitmap.CompressFormat.PNG, 100, it)) }
                        val name = "$base-" + dsStamp() + ".png"
                        shareFile(folder.export(tmp, name, "image/png"), name, "image/png", "分享截图")
                    } finally { bitmap.recycle(); tmp.delete() }
                }
                withContext(Dispatchers.Main) { if (foreground) activity.startActivity(intent) }
            }
        }
    }

    suspend fun run() = withContext(Dispatchers.Default) {
        var track: DsSpeaker? = null
        try {
            loadGame()
            track = runCatching { DsSpeaker() }.getOrNull()
            val audio = ShortArray(4096)
            var deadline = System.nanoTime()
            var paused = false
            ready = true
            // Keep at most one immutable frame pending. A slow UI must not stall the audio clock.
            val presenting = java.util.concurrent.atomic.AtomicBoolean(false)
            val display = IntArray(pixels.size*16)
            var count = 0
            var suspended = false
            while (isActive) {
                tools.process(handle)
                if(tools.restored) {tools.restored=false; deadline=System.nanoTime(); pendingSave=null}
                if(!foreground && !suspended) autoSave()
                suspended=!foreground
                val cmd = commands.tryReceive().getOrNull()
                if (cmd == DsAction.EXIT) { prefs.edit().remove("interrupted").apply(); autoSave(); break }
                if (cmd != null) {
                    try { action(cmd) }
                    catch (e: CancellationException) { throw e }
                    catch (e: Exception) {
                        hint = if (cmd == DsAction.LOAD) "无法读档，请核对游戏和第二卡槽" else "操作失败，请检查目录权限与空间"
                    } finally { busy = false }
                    deadline = System.nanoTime()
                }
                if ((!foreground && cast.link==null) || menu.isNotEmpty()) {
                    if (!paused) {
                        paused = true
                        releaseInput()
                        track?.pause()
                        video?.pause()
                        runCatching { flush() }.onFailure { hint = "存档写入失败" }
                    }
                    delay(24)
                    continue
                }
                if (paused) {
                    video?.resume()
                    paused = false
                    deadline = System.nanoTime()
                }
                val peer=cast.link
                val pressed: Int
                val stylus: Int
                synchronized(this@DsSession) {
                    val pad = hardware.get()
                    val repeat = pad ushr 16 and 3
                    pressed = if (peer!=null) peer.buttons() and 4095 else tools.macros.track.sample((keys.get() or (pad and 4095) or pendingKeys or repeat or controls.sequences.sample()) and (if(count and 2==0)-1 else (rapid or repeat).inv()))
                    stylus = peer?.controls?.touch ?: if (pendingTouch >= 0) pendingTouch else touch.get()
                    pendingKeys = 0
                    pendingTouch = -1
                }
                val n = DsCore.frame(handle, pressed, stylus, if(hardware.get() and 4096!=0) 4 else speed, pixels, audio)
                check(n >= 0) { "核心已停止运行" }
                track?.let { speaker ->
                    try {
                        speaker.write(audio, n, muted || peer!=null)
                    } catch (_: IllegalStateException) {
                        speaker.close()
                        track = runCatching { DsSpeaker() }.getOrNull()
                    }
                }
                if(tools.rewind && !recording)tools.history.tick(this,pixels){DsCore.dump(handle,true)}
                peer?.video(pixels,256,384)
                peer?.audio(audio,n)
                val filtered=frames.render(pixels,256,384,filter)
                val w=256*frames.scale
                val h=384*frames.scale
                video?.let { encoder ->
                    try {
                        encoder.observe(pressed, rapid)
                        encoder.append(videoScaler.convert(filtered,w,h,filter), true, audio, n)
                        seconds = (encoder.elapsedNanos() / 1_000_000_000).toInt()
                        if (encoder.elapsedNanos() >= recordingLimitNanos) finishVideo()
                    } catch (e: Exception) {
                        encoder.close()
                        video = null
                        recording = false
                        hint = "录制失败，请检查权限与空间"
                    }
                }
                if (presenting.compareAndSet(false, true)) {
                    filtered.copyInto(display,0,0,w*h)
                    launch(Dispatchers.Main.immediate) {
                        try {
                            if(image.width!=w)image=Bitmap.createBitmap(w,h,Bitmap.Config.ARGB_8888)
                            image.setPixels(display,0,w,0,0,w,h)
                            frame++
                        } finally {
                            presenting.set(false)
                        }
                    }
                }
                if (++count % 60 == 0) runCatching { flush() }.onFailure { hint = "存档写入失败" }
                deadline += 16715100L
                val wait = deadline - System.nanoTime()
                if (wait > 1000000) delay(wait / 1000000)
                if (wait < -60000000) deadline = System.nanoTime()
            }
        } finally {
            feedback.stop()
            ready = false
            track?.close()
            if (handle != 0L) {
                try {
                    try { flush() } finally { finishVideo() }
                } finally {
                    video?.close()
                    DsCore.close(handle)
                    handle = 0
                }
            }
        }
    }
}
