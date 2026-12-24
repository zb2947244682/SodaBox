package com.jdjy.litebox

import android.content.ContentResolver
import android.content.ContentValues
import android.graphics.Bitmap
import android.net.Uri
import android.os.Environment
import android.provider.MediaStore
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.LifecycleResumeEffect
import com.google.zxing.BarcodeFormat
import com.google.zxing.qrcode.QRCodeWriter
import com.zui.compose.*
import kotlinx.coroutines.*
import org.json.JSONObject

internal const val qrEndpoint = "https://passport.bilibili.com/x/passport-login/web/qrcode/"
internal const val navEndpoint = "https://api.bilibili.com/x/web-interface/nav"

// Keep a single QR until the user checks it, cancels, or receives an expiry response.
internal class BiliLogin(private val request: suspend (String) -> JSONObject) {
    private var key: String? = null
    private var confirmed = false
    var busy by mutableStateOf(false)
        private set

    var image by mutableStateOf<Bitmap?>(null)
        private set

    var message by mutableStateOf("检查登录中…")
        private set

    var loggedIn by mutableStateOf(false)
        private set

    var expired by mutableStateOf(false)
        private set

    var signing by mutableStateOf(false)
        private set

    fun reset() {
        key = null
        image = null
        confirmed = false
        signing = false
        loggedIn = false
        expired = false
        message = "未登录"
    }

    suspend fun begin() {
        if (busy || signing) return
        busy = true
        message = "正在生成二维码…"
        try {
            generate()
            signing = true
            expired = false
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            message = "无法生成二维码，请检查网络后重试"
        } finally {
            busy = false
        }
    }

    private suspend fun generate() {
        val seed = request(qrEndpoint + "generate")
        currentCoroutineContext().ensureActive()
        val id = seed.getString("qrcode_key")
        require(id.matches(Regex("[A-Za-z0-9_-]{1,256}")))
        val matrix = QRCodeWriter().encode(seed.getString("url"), BarcodeFormat.QR_CODE, 512, 512)
        image =
            Bitmap.createBitmap(
                IntArray(512 * 512) { if (matrix[it % 512, it / 512]) 0xff101421.toInt() else -1 },
                512,
                512,
                Bitmap.Config.ARGB_8888,
            )
        key = id
        message = "请用哔哩哔哩扫码并确认，返回后可点「我已登录」"
    }

    // Exactly one QR status request per tap. After confirmation only verify the saved session.
    suspend fun check(manual: Boolean): Boolean {
        if (busy || (!manual && signing)) return false
        busy = true
        message = "正在核实登录状态…"
        try {
            val id = key
            if (id != null) {
                val result = request(qrEndpoint + "poll?qrcode_key=" + id)
                currentCoroutineContext().ensureActive()
                when (result.getInt("code")) {
                    0 -> {
                        confirmed = true
                        image = null
                        key = null
                    }
                    86090 -> {
                        image = null
                        message = "已扫码，请在哔哩哔哩确认后再点「我已登录」"
                        return false
                    }
                    86101 -> {
                        message = "尚未检测到扫码，请扫码并确认后再试"
                        return false
                    }
                    86038 -> {
                        reset()
                        expired = true
                        message = "二维码已过期，请刷新后重新扫码"
                        return false
                    }
                    else -> {
                        reset()
                        message = "扫码登录未完成，请重新扫码"
                        return false
                    }
                }
            }
            val nav = request(navEndpoint)
            currentCoroutineContext().ensureActive()
            val wasSigning = signing
            loggedIn = nav.optBoolean("isLogin")
            if (loggedIn) {
                signing = false
                expired = false
                confirmed = false
                message = "已登录 · " + nav.optString("uname")
                return wasSigning
            }
            message =
                when {
                    confirmed -> "扫码已确认，但尚未获取到账号，请点「我已登录」重试"
                    expired -> "二维码已过期，请刷新后重新扫码"
                    else -> "未登录"
                }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            message = "无法核实登录状态，请检查网络后重试"
        } finally {
            busy = false
        }
        return false
    }
}

internal fun saveLoginQr(resolver: ContentResolver, image: Bitmap): Uri {
    val values =
        ContentValues().apply {
            put(
                MediaStore.Images.Media.DISPLAY_NAME,
                "LiteBox-QR-${System.currentTimeMillis()}.png",
            )
            put(MediaStore.Images.Media.MIME_TYPE, "image/png")
            put(MediaStore.Images.Media.RELATIVE_PATH, Environment.DIRECTORY_PICTURES + "/汽水盒子")
            put(MediaStore.Images.Media.IS_PENDING, 1)
        }
    val uri = checkNotNull(resolver.insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values))
    try {
        checkNotNull(resolver.openOutputStream(uri)).use {
            check(image.compress(Bitmap.CompressFormat.PNG, 100, it))
        }
        val ready = ContentValues().apply { put(MediaStore.Images.Media.IS_PENDING, 0) }
        check(resolver.update(uri, ready, null, null) == 1)
        return uri
    } catch (e: Exception) {
        runCatching { resolver.delete(uri, null, null) }
        throw e
    }
}

@Composable
private fun SaveLoginQr(image: Bitmap, enabled: Boolean) {
    val ctx = LocalContext.current
    val scope = rememberCoroutineScope()
    var saving by remember(image) { mutableStateOf(false) }
    var saved by remember(image) { mutableStateOf(false) }
    var error by remember(image) { mutableStateOf("") }
    fun save() {
        if (saving || saved) return
        saving = true
        error = ""
        scope.launch {
            try {
                withContext(Dispatchers.IO) { saveLoginQr(ctx.contentResolver, image) }
                saved = true
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                error = "保存失败，请检查可用空间和相册权限后重试"
            } finally {
                saving = false
            }
        }
    }
    ZuiButton(
        { save() },
        modifier = Modifier.fillMaxWidth(),
        variant = ButtonVariant.Secondary,
        enabled = enabled && !saved,
        loading = saving,
    ) {
        ZuiIcon(if (saved) Lucide.CircleCheck else Lucide.Image, null, size = 18.dp)
        ZuiText(
            when {
                saving -> "正在保存…"
                saved -> "已保存到相册"
                else -> "保存到相册"
            }
        )
    }
    Label(
        error.ifBlank { "在哔哩哔哩「扫一扫」中从相册选图。请勿分享登录二维码，使用后建议删除。" },
        13,
        if (error.isBlank()) sub else rose,
    )
}

@Composable
internal fun LoginControls(enabled: Boolean, onSuccess: () -> Unit) {
    val auth = remember { BiliLogin { url -> withContext(Dispatchers.IO) { json(url) } } }
    val scope = rememberCoroutineScope()
    LifecycleResumeEffect(auth) {
        if (!auth.signing) scope.launch { auth.check(manual = false) }
        onPauseOrDispose {}
    }
    var open by remember { mutableStateOf(false) }
    ZuiButton(
        { open = true },
        variant = ButtonVariant.Secondary,
        enabled = enabled,
        size = ZuiSize.Small,
    ) {
        ZuiIcon(
            Lucide.User,
            null,
            size = 16.dp,
            tint = if (auth.loggedIn) androidx.compose.ui.graphics.Color(0xff76e6d3) else accent,
        )
        ZuiText(
            when {
                auth.signing -> "继续登录"
                auth.loggedIn -> "已登录"
                auth.expired -> "重新登录"
                else -> "账号登录"
            }
        )
    }
    ZuiBottomSheet(open, { open = false }) {
        Label("哔哩哔哩账号", 18, ink, true)
        Label(auth.message, 14, accent)
        auth.image?.let { image ->
            Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
                Image(image.asImageBitmap(), "登录二维码", Modifier.size(220.dp))
            }
            SaveLoginQr(image, enabled && !auth.busy)
        }
        if (enabled && !auth.busy)
            ZuiWrap {
                if (auth.signing) {
                    Action("我已登录", true) {
                        scope.launch {
                            if (auth.check(manual = true)) {
                                open = false
                                onSuccess()
                            }
                        }
                    }
                    Action("取消扫码") { auth.reset() }
                } else {
                    if (auth.loggedIn)
                        Action("退出登录") {
                            android.webkit.CookieManager.getInstance().removeAllCookies {
                                auth.reset()
                                open = false
                                onSuccess()
                            }
                        }
                    else
                        Action(if (auth.expired) "刷新二维码" else "扫码登录") {
                            scope.launch { auth.begin() }
                        }
                    Action("检查登录") { scope.launch { auth.check(manual = true) } }
                }
            }
    }
}
