package com.jdjy.litebox

import com.jdjy.transfer.forScan
import com.jdjy.updates.Receipt
import com.jdjy.updates.ReceiveSheet
import com.jdjy.transfer.DataKind
import com.jdjy.transfer.dataKind

import android.content.Intent
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.*
import androidx.compose.runtime.*
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import java.io.File
import java.net.Socket
import kotlinx.coroutines.*

@Composable
internal fun HomeActivity.RemotePage(back: () -> Unit, requestIntent: Intent?, consumed: () -> Unit) {
    val scope = rememberCoroutineScope()
    var ticket by remember { mutableStateOf<FileTicket?>(null) }
    var socket by remember { mutableStateOf<Socket?>(null) }
    var task by remember { mutableStateOf<Job?>(null) }
    var message by remember { mutableStateOf("") }
    var receipt by remember { mutableStateOf<Receipt?>(null) }
    var filename by remember { mutableStateOf("") }
    var saving by remember { mutableStateOf(false) }
    fun cancel() {
        task?.cancel()
        socket?.close()
    }
    DisposableEffect(Unit) { onDispose { cancel() } }
    fun transfer(uri: Uri?) {
        val request = ticket
        ticket = null
        if (uri == null || request == null) {
            message = "已取消或二维码失效，请重新扫码"
            return
        }
        val connection = Socket()
        socket = connection
        if (request.download) {
            receipt = Receipt.BUSY
            filename = request.name
        }
        message = "正在连接电脑…"
        task = scope.launch {
            try {
                val bytes = withContext(Dispatchers.IO) {
                    var last = android.os.SystemClock.elapsedRealtime()
                    var previous = 0L
                    val progress: (Long) -> Unit = { count ->
                        val now = android.os.SystemClock.elapsedRealtime()
                        if (now - last > 200) {
                            val speed = (count - previous) * 1000 / (now - last)
                            previous = count
                            last = now
                            scope.launch(Dispatchers.Main) {
                                if (socket === connection && !saving) message =
                                    "已传输 " + com.jdjy.updates.quantity(count) + " · " + com.jdjy.updates.quantity(speed) + "/s"
                            }
                        }
                    }
                    if (request.download) {
                        val tmp = File.createTempFile("soda-receive-", ".part", cacheDir)
                        try {
                            val size = tmp.outputStream().use { request.exchange(connection,null,it,progress) }
                            withContext(Dispatchers.Main) { saving = true; message = "正在保存文件…" }
                            requireNotNull(contentResolver.openOutputStream(uri,"w")).use { dest ->
                                tmp.inputStream().use { it.copyTo(dest) }
                            }
                            size
                        } finally { tmp.delete() }
                    } else {
                        requireNotNull(contentResolver.openInputStream(uri)).use {
                            request.exchange(connection,it,null,progress)
                        }
                    }
                }
                message = "传输完成，共 $bytes 字节"
                if (request.download) receipt = Receipt.DONE
            } catch (_: Exception) {
                if (request.download) receipt = if (isActive) Receipt.ERROR else null
                message = when {
                    !isActive -> "已取消传输"
                    saving -> "保存失败，请检查剩余空间"
                    else -> "传输失败，请检查局域网和剩余空间，在电脑重新生成二维码"
                }
            } finally {
                connection.close()
                saving = false
                socket = null
            }
        }
    }
    val pick = rememberLauncherForActivityResult(OpenDocument()) { transfer(it) }
    val save = rememberLauncherForActivityResult(CreateDocument("application/octet-stream")) { transfer(it) }
    val scan = rememberLauncherForActivityResult(ScanContract()) { result ->
        val code = result.contents ?: return@rememberLauncherForActivityResult
        if (dataKind(code) == DataKind.APK) {
            startActivity(Intent(this@RemotePage, ApkReceiveActivity::class.java).putExtra("dataCode",code).forScan())
            return@rememberLauncherForActivityResult
        }
        val parsed = runCatching { FileTicket(code) }.getOrNull()
        if (parsed == null) message = "请扫描安装包或文件传输码，游戏数据请用模拟器接收"
        else {
            ticket = parsed
            if (parsed.download) save.launch(parsed.name) else pick.launch(arrayOf("*/*"))
        }
    }
    fun scanFile() {
        scan.launch(ScanOptions().setDesiredBarcodeFormats(ScanOptions.QR_CODE).setBeepEnabled(false)
            .setPrompt("扫码接收数据"))
    }
    val permission = rememberLauncherForActivityResult(RequestPermission()) {
        if (it) scanFile() else message = "请允许访问局域网后重试"
    }
    fun beginScan() {
        message = ""
        if (android.os.Build.VERSION.SDK_INT >= 37)
            permission.launch(android.Manifest.permission.ACCESS_LOCAL_NETWORK)
        else scanFile()
    }
    LaunchedEffect(requestIntent) {
        requestIntent?.receiveAction() ?: return@LaunchedEffect
        consumed()
        if (socket != null || ticket != null) message = "请先完成当前传输"
        else beginScan()
    }
    Stack {
        ToolHeader("远程协助", back) {}
        if (socket == null) {
            Label("远程协助", 18, ink, true)
            Label("电脑上选择「远程协助」生成连接码。支持直连和中继。", 15, sub)
            Action("扫码连接电脑", true) {
                startActivity(Intent(this@RemotePage, WatchActivity::class.java).putExtra("scanRemote", true))
            }
            Action("使用连接码") {
                startActivity(Intent(this@RemotePage, WatchActivity::class.java))
            }
        }
        Label("文件传输", 18, ink, true)
        Label("在电脑的「远程协助」中选择发送或接收文件。两端连接同一局域网，每次扫码传一个文件。", 15, sub)
        if (socket == null) {
            Action("扫码接收数据", true) { beginScan() }
        } else if (!saving && receipt == null) Action("取消传输") { cancel() }
        if (message.isNotEmpty() && receipt == null) Label(message, 14, accent)
    }
    receipt?.let { state ->
        ReceiveSheet("文件", state, message, translateLabel, close = {
            if (state == Receipt.BUSY) cancel()
            else { receipt = null; message = "" }
        }, cancellable = !saving, hint = filename)

    }
}
