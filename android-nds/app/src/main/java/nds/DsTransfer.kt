package com.jdjy.litebox

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.journeyapps.barcodescanner.*
import java.io.*
import java.net.*
import java.security.MessageDigest
import kotlinx.coroutines.*

internal suspend fun Context.dsOffer(request: SendRequest, tmp: File): LanPayload {
    if (request.kind == SendKind.APP || request.kind == SendKind.VIDEO) return mediaPayload(this, request, nds = true)
    val game = requireNotNull(request.file)
    buildDsArchive(game, tmp, request.kind, false)
    require(tmp.length() in 1..(1024L shl 20))
    val sha = digest(Uri.fromFile(tmp)).joinToString("") { "%02x".format(it) }
    return LanPayload("litends", game.stem + ".zip", tmp.length(), sha) { tmp.inputStream() }
}

internal suspend fun Context.dsReceive(tree: Uri, code: String, progress: (String) -> Unit = {}): String {
    if (code.startsWith("litevideo://")) return receiveMovie(this,tree,code,true,progress)
    val (ip, port, token, hash) = Regex("""litends://(\d{1,3}(?:\.\d{1,3}){3}):(\d{1,5})/([a-f0-9]{32})/([a-f0-9]{64})""")
        .matchEntire(code)?.destructured ?: throw ReceiveFailure("请扫描 NDS 分享码。")
    val address = InetAddress.getByAddress(ip.split('.').map { it.toInt().also { n -> require(n in 0..255) }.toByte() }.toByteArray())
    require(address.isSiteLocalAddress && port.toInt() in 1024..65535)
    return Socket().use { socket ->
        socket.connect(InetSocketAddress(address,port.toInt()), 10000)
        socket.soTimeout = 30000
        socket.getOutputStream().write(token.toByteArray())
        val input = DataInputStream(socket.getInputStream().buffered())
        val n = input.readInt()
        val size = input.readInt()
        require(n in 1..1024 && size in 1..(1024 shl 20))
        require(size*2L < cacheDir.usableSpace)
        input.readFully(ByteArray(n))
        val tmp = File.createTempFile("ds-lan", ".zip",cacheDir)
        try {
            val digest = MessageDigest.getInstance("SHA-256")
            val meter = com.jdjy.updates.TransferMeter(size.toLong(), "正在接收", "正在校验", progress)
            meter.report(0)
            tmp.outputStream().use { output ->
                val buffer = ByteArray(65536)
                var remaining = size
                while (remaining > 0) {
                    currentCoroutineContext().ensureActive()
                    val count = input.read(buffer,0,minOf(buffer.size,remaining))
                    require(count > 0)
                    digest.update(buffer,0,count)
                    output.write(buffer,0,count)
                    remaining -= count
                    meter.report((size - remaining).toLong())
                }
            }
            require(digest.digest().joinToString("") { "%02x".format(it) } == hash)
            val name = dsImport(tree, Uri.fromFile(tmp), true)
            runCatching { socket.getOutputStream().write(1) }
            name
        } finally { tmp.delete() }
    }
}

internal sealed interface DsTransfer {
    data class Send(val request: SendRequest) : DsTransfer
    data class Receive(val apk: Boolean, val scanned: String? = null) : DsTransfer
    data class Videos(val game: Cartridge) : DsTransfer
}

@Composable
internal fun DsTransfers(task: DsTransfer, tree: Uri?, finish: (String) -> Unit) {
    val ctx = LocalContext.current
    var allowed by remember { mutableStateOf(false) }
    val permissions = rememberLauncherForActivityResult(RequestMultiplePermissions()) { result ->
        if (result.values.all { it }) allowed = true else finish("请允许相机或局域网权限后重试。")
    }
    LaunchedEffect(task) {
        val required = buildList {
            if (Build.VERSION.SDK_INT >= 37) add(Manifest.permission.ACCESS_LOCAL_NETWORK)
            if (task is DsTransfer.Receive && task.scanned == null) add(Manifest.permission.CAMERA)
        }.filter { ctx.checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED }
        if (required.isEmpty()) allowed = true else permissions.launch(required.toTypedArray())
    }
    if (!allowed) return
    var send by remember(task) { mutableStateOf((task as? DsTransfer.Send)?.request) }
    val request = send
    if (request != null) {
        val tmp = remember { File(ctx.cacheDir, "ds-send-" + java.util.UUID.randomUUID() + ".zip") }
        DisposableEffect(tmp) { onDispose { tmp.delete() } }
        SendDialog(request, { ctx.dsOffer(it,tmp) },finish)
    } else if (task is DsTransfer.Videos) {
        var choices by remember { mutableStateOf(emptyList<Cartridge>()) }
        LaunchedEffect(task) {
            choices = withContext(Dispatchers.IO) {
                runCatching { ctx.dsFolder(task.game).movies(task.game.stem) }.getOrDefault(emptyList())
            }
            if (choices.isEmpty()) finish("没有可发送的录像。")
        }
        ConsoleDialog(onDismissRequest = { finish("") }, scrollContent = false) {
            ConsolePanel {
                Label("选择录像",18,ink,true)
                LazyColumn(Modifier.weight(1f,fill=false),verticalArrangement=Arrangement.spacedBy(8.dp)) {
                    items(choices) { movie -> MenuAction(movie.name) { send = SendRequest(SendKind.VIDEO,movie) } }
                }
                MenuAction("取消") { finish("") }
            }
        }
    } else if (task is DsTransfer.Receive) {
        var code by remember { mutableStateOf("") }
        fun scanOptions() = ScanOptions().setDesiredBarcodeFormats(ScanOptions.QR_CODE)
            .setBeepEnabled(false).setOrientationLocked(true)
            .setPrompt(com.jdjy.feedback.uiText("扫码接收数据"))
        val scanner = rememberLauncherForActivityResult(ScanContract()) {
            val text = it.contents
            when {
                text == null -> finish("")
                if (task.apk) text.startsWith("liteapk://") else text.startsWith("litends://") || text.startsWith("litevideo://") -> code = text
                else -> finish("二维码类型不符。")
            }
        }
        LaunchedEffect(task) {
            if (task.scanned != null) { code = task.scanned; return@LaunchedEffect }
            scanner.launch(scanOptions())
        }
        if (code.isEmpty()) return
        val translate = { text: String -> com.jdjy.feedback.uiText(text) }
        if (task.apk) {
            com.jdjy.updates.ApkReceipt(code, translate, { finish("") }) {
                code = ""
                scanner.launch(scanOptions())
            }
        } else {
            val movie = code.startsWith("litevideo:")
            com.jdjy.updates.GameReceipt(if (movie) "MP4" else "NDS",
                if (movie) "接收录像后，将按当前设置保留或清理旧录像。"
                else "将覆盖同名游戏和存档。请仅接收可信来源的文件。",
                translate, close = { finish("") }, completed = {}) { progress ->
                try { ctx.dsReceive(requireNotNull(tree), code, progress) }
                catch (e: ReceiveFailure) { throw com.jdjy.updates.ReceiptFailure(e.reason) }
            }
        }
    }
}
