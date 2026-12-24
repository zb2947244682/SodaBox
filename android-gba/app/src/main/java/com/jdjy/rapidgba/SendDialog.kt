package com.jdjy.rapidgba

import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.*

@Composable
internal fun SendDialog(request: SendRequest, tvTarget: String? = null, finish: (String) -> Unit) {
    val ctx = LocalContext.current
    var sender by remember(request) { mutableStateOf<LanSender?>(null) }
    var sending by remember(request) { mutableStateOf(false) }
    DisposableEffect(request) { onDispose { sender?.close() } }
    LaunchedEffect(request) {
        try {
            val payload = withContext(Dispatchers.IO) { outgoing(ctx, request) }
            var active: LanSender? = null
            try {
                withContext(Dispatchers.IO) { active = LanSender(payload, tvTarget?.let(::tvSenderAddress) ?: lanIp()) }
                val session = requireNotNull(active)
                sender = session
                if (tvTarget != null) withContext(Dispatchers.IO) { inviteTv(tvTarget, session.code) }
                withContext(Dispatchers.IO) { session.serve { sending = true } }
                finish("对方已接收")
            } finally { active?.close() }
        } catch (e: CancellationException) {
            throw e
        } catch (e: ReceiveFailure) {
            finish(e.reason)
        } catch (_: java.net.SocketTimeoutException) {
            finish("扫码或接收超时，请重新发送。")
        } catch (_: Exception) {
            finish("发送失败，请检查局域网连接和文件权限。")
        }
    }
    ConsoleDialog(onDismissRequest = { finish("") }, scrollContent = false) {
        Column(Modifier.verticalScroll(rememberScrollState())) {
            ConsolePanel {
                Label(if (request.kind == SendKind.APP && request.file != null) "发送 APK" else request.kind.label, 18, ink, true)
                request.file?.let { Label(it.name, 14, sub) }
                val code = sender?.code
                if (sending) Label("正在传输，请保持此页面打开", 15, accent)
                else if (tvTarget != null && code != null) Label("请在电视上确认接收", 16, accent)
                else if (code == null) Label("正在准备并校验文件…", 15, sub)
                else {
                    val qr = remember(code) { shareQr(code) }
                    Image(qr, "扫码接收", Modifier.align(Alignment.CenterHorizontally).size(245.dp))
                    val action = "扫码接收数据"
                    Label("对方在设置中点「$action」扫码。3 分钟内有效，局域网明文传输，仅向可信设备展示。", 14, sub)
                    if (request.kind == SendKind.BOTH && "/both/" !in code)
                        Label("没有可用存档，仅发送 ROM。", 14, accent)
                }
                ConsoleAction("取消") { finish("") }
            }
        }
    }
}

internal fun shareQr(code: String): androidx.compose.ui.graphics.ImageBitmap {
    val bits = com.google.zxing.qrcode.QRCodeWriter().encode(
        code, com.google.zxing.BarcodeFormat.QR_CODE, 600, 600)
    val pixels = IntArray(600 * 600) { if (bits[it % 600, it / 600]) -16777216 else -1 }
    return android.graphics.Bitmap.createBitmap(pixels, 600, 600, android.graphics.Bitmap.Config.ARGB_8888).asImageBitmap()
}
