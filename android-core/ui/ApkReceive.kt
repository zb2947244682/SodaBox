package com.jdjy.litebox

import com.jdjy.transfer.takeScan
import com.jdjy.updates.loadCatalog
import com.jdjy.transfer.DataKind
import com.jdjy.transfer.dataKind

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts.RequestPermission
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import com.jdjy.flashcast.ui.theme.FlashCastTheme
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions

internal class ReceiveFailure(val reason: String) : Exception(reason)

class ApkReceiveActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (!intent.takeScan()) {
            finish()
            return
        }
        setContent { FlashCastTheme { Receiver() } }
    }

    @Composable private fun Receiver() {
        val locales = androidx.compose.ui.platform.LocalConfiguration.current.locales
        val translate = remember(locales) {
            val catalog = loadCatalog(locales, emulator = false)
            val tr: (String) -> String = { value -> catalog?.translate(value) ?: value }
            tr
        }
        var message by rememberSaveable { mutableStateOf("") }
        var ticket by rememberSaveable { mutableStateOf<String?>(null) }
        fun receive(code: String?) {
            if (code == null) { finish(); return }
            if (dataKind(code) == DataKind.APK) ticket = code
            else message = "此处接收安装包。游戏数据请使用模拟器扫码接收。"
        }
        val scanner = rememberLauncherForActivityResult(ScanContract()) { receive(it.contents) }
        var retryRequested by remember { mutableStateOf(false) }
        fun scan() {
            val code = intent.getStringExtra("dataCode")
            if (code != null) {
                intent.removeExtra("dataCode")
                receive(code)
                return
            }
            // Only an explicit retry can reopen the camera.
            if (!retryRequested) { finish(); return }
            retryRequested = false
            scanner.launch(ScanOptions().setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                .setBeepEnabled(false).setPrompt(translate("扫码接收数据")))
        }
        val access = rememberLauncherForActivityResult(RequestPermission()) {
            if (it) scan() else message = "请允许访问局域网后重新扫码。"
        }
        fun start() {
            if (android.os.Build.VERSION.SDK_INT >= 37) access.launch(android.Manifest.permission.ACCESS_LOCAL_NETWORK)
            else scan()
        }
        var started by rememberSaveable { mutableStateOf(false) }
        LaunchedEffect(Unit) { if (!started) { started = true; start() } }
        fun retry() { ticket = null; message = ""; retryRequested = true; start() }
        ticket?.let { code ->
            com.jdjy.updates.ApkReceipt(code, translate, { finish() }, ::retry)
        }
        if (message.isNotEmpty()) com.jdjy.updates.ReceiveSheet("APK", com.jdjy.updates.Receipt.ERROR,
            message, translate, { finish() }, "重新扫码", ::retry)
    }
}

internal suspend fun receiveApk(ctx: android.content.Context, code: String, progress: (String) -> Unit = {}) =
    com.jdjy.updates.receivePackage(ctx, code, progress) { ReceiveFailure(it) }
