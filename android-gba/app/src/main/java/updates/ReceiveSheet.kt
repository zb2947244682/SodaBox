package com.jdjy.updates

import com.jdjy.theme.themeSurface

import com.jdjy.feedback.LocalGameColors
import android.content.Intent
import android.net.Uri
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.StartActivityForResult
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.*
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.*
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.*
import androidx.compose.ui.window.*
import androidx.core.content.FileProvider
import java.io.File
import kotlinx.coroutines.*

internal enum class Receipt(val title: String) {
    CONFIRM("确认接收"), BUSY("正在接收"), DONE("接收完成"), ERROR("接收失败"), INSTALL("安装收到的 APK？")
}

private val ink @Composable get() = LocalGameColors.current?.text ?: Color(0xfff1f5ff)
private val dim @Composable get() = LocalGameColors.current?.muted ?: Color(0xffc4c0df)
private val gold @Composable get() = LocalGameColors.current?.highlight ?: Color(0xffffdb91)
private val meterLine = Regex("""(.+?)  (\d{1,3})%\n(.+?) · (.+/s)""")

@Composable private fun TextLine(value: String, size: Int, color: Color, bold: Boolean = false, modifier: Modifier = Modifier) {
    BasicText(value, modifier, style = TextStyle(color = color, fontSize = size.sp, lineHeight = (size + 6).sp,
        fontWeight = if (bold) FontWeight.Bold else FontWeight.Normal))
}

@Composable private fun RowScope.Action(name: String, primary: Boolean, click: () -> Unit) {
    val colors = LocalGameColors.current?.let { if (primary) it.action else it.button } ?: if (primary) listOf(Color(0xffffebb5), Color(0xffffbf6e))
        else listOf(Color(0xff49437f), Color(0xff2c2951))
    val shape = com.jdjy.rapidgba.square
    Box(Modifier.weight(1f).clip(shape).themeSurface(com.jdjy.rapidgba.palette,colors.first())
        .border(1.dp, if (primary) gold else Color(0x688c87ce), shape)
        .clickable(role = Role.Button, onClick = click).heightIn(min = 48.dp).padding(8.dp),
        contentAlignment = Alignment.Center) {
        TextLine(name, 16, if (primary) LocalGameColors.current?.onPrimary ?: Color(0xff281e35) else ink, true)
    }
}

@Composable internal fun ReceiveSheet(
    kind: String, stage: Receipt, message: String, translate: (String) -> String,
    close: () -> Unit, primary: String = "", action: (() -> Unit)? = null,
    cancellable: Boolean = true, hint: String = "",
) {
    val busy = stage == Receipt.BUSY
    val color = when (stage) {
        Receipt.ERROR -> LocalGameColors.current?.danger ?: Color(0xffffa7a9)
        Receipt.DONE, Receipt.INSTALL -> LocalGameColors.current?.positive ?: Color(0xff8de8ce)
        else -> gold
    }
    val parts = if (busy) meterLine.matchEntire(message)?.groupValues else null
    val percent = parts?.get(2)?.toIntOrNull()?.coerceIn(0, 100)
    Dialog(onDismissRequest = { if (!busy || cancellable) close() },
        properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false,
            dismissOnClickOutside = false, dismissOnBackPress = !busy || cancellable)) {
        com.jdjy.controller.GuardTvDialog()
        BoxWithConstraints(Modifier.fillMaxSize().safeDrawingPadding()) {
            val portrait = maxHeight > maxWidth
            val shape = if (portrait) RoundedCornerShape(topStart = 22.dp, topEnd = 22.dp) else RoundedCornerShape(22.dp)
            Column(Modifier.align(if (portrait) Alignment.BottomCenter else Alignment.Center)
                .widthIn(max = 560.dp).fillMaxWidth().heightIn(max = maxHeight * .94f)
                .background(Brush.linearGradient(LocalGameColors.current?.card ?: listOf(Color(0xff302c58), Color(0xff13132c))), shape)
                .padding(18.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    Canvas(Modifier.size(42.dp).background(color.copy(alpha = .13f), RoundedCornerShape(13.dp))) {
                        val u = size.width / 24
                        fun line(x: Int, y: Int, a: Int, b: Int) =
                            drawLine(color, Offset(x*u,y*u), Offset(a*u,b*u), 1.6f*u, StrokeCap.Round)
                        when (stage) {
                            Receipt.ERROR -> { line(12,6,12,13); line(12,17,12,17) }
                            Receipt.INSTALL, Receipt.DONE -> { line(6,12,10,16); line(10,16,18,8) }
                            else -> {
                                line(12,5,12,14); line(8,10,12,14); line(12,14,16,10)
                                line(5,15,5,18); line(5,18,19,18); line(19,18,19,15)
                            }
                        }
                    }
                    TextLine(translate(stage.title), 19, ink, true, Modifier.weight(1f))
                    TextLine(translate(kind), 13, color, true)
                }
                Column(Modifier.weight(1f, fill = false).fillMaxWidth().verticalScroll(rememberScrollState())
                    .background(LocalGameColors.current?.surface ?: Color(0x55070922), RoundedCornerShape(16.dp)).padding(15.dp),
                    verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    if (parts != null && percent != null) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            TextLine(translate(parts[1]), 15, ink, true, Modifier.weight(1f))
                            TextLine("$percent%", 21, gold, true)
                        }
                        Box(Modifier.fillMaxWidth().height(7.dp).clip(RoundedCornerShape(50)).background(LocalGameColors.current?.edge ?: Color(0xff494575))
                            .progressSemantics(percent / 100f)) {
                            Spacer(Modifier.fillMaxHeight().fillMaxWidth(percent / 100f).background(gold))
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            TextLine(parts[3], 13, dim, modifier = Modifier.weight(1f))
                            TextLine(parts[4], 13, ink, true)
                        }
                    } else if (stage == Receipt.INSTALL) {
                        message.lines().forEachIndexed { i, line ->
                            TextLine(if (i < 2) line else translate(line), if (i == 0) 17 else 14,
                                if (i == 0) ink else dim, i == 0)
                        }
                    } else TextLine(if (stage == Receipt.DONE) message else translate(message), 15, ink)
                    if (hint.isNotBlank()) TextLine(translate(hint), 14, dim)
                }
                if (!busy || cancellable) Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    val label = when {
                        busy -> "取消接收"
                        stage == Receipt.CONFIRM || stage == Receipt.INSTALL -> "取消"
                        else -> "关闭"
                    }
                    Action(translate(label), action == null && !busy, close)
                    if (action != null) Action(translate(primary), true, action)
                }
            }
        }
    }
}

// Keep the permission round trip and the verifier identical in all three apps.
@Composable internal fun ApkReceipt(code: String, translate: (String) -> String, close: () -> Unit, rescan: () -> Unit) {
    val ctx = LocalContext.current
    var path by rememberSaveable(code) { mutableStateOf("") }
    var info by rememberSaveable(code) { mutableStateOf("") }
    var failure by rememberSaveable(code) { mutableStateOf("") }
    var status by remember(code) { mutableStateOf("正在接收并校验 APK…") }
    var warning by remember(code) { mutableStateOf("") }
    LaunchedEffect(code) {
        if (path.isNotEmpty() || failure.isNotEmpty()) return@LaunchedEffect
        try {
            val received = withContext(Dispatchers.IO) {
                receivePackage(ctx, code, { status = it }) { ReceiptError(it) }
            }
            path = received.first.path
            info = received.second
        } catch (e: CancellationException) { throw e }
        catch (e: ReceiptError) { failure = e.message.orEmpty() }
        catch (_: Exception) { failure = "接收失败，请检查局域网连接并重新扫码。" }
    }
    fun install() {
        runCatching {
            val file = File(path)
            check(file.isFile)
            val uri = FileProvider.getUriForFile(ctx, ctx.packageName + ".share", file)
            ctx.startActivity(Intent(Intent.ACTION_VIEW).setDataAndType(uri, "application/vnd.android.package-archive")
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION))
        }.onSuccess { close() }.onFailure { warning = "无法打开系统安装器，请检查安装权限或重新接收。" }
    }
    val access = rememberLauncherForActivityResult(StartActivityForResult()) {
        if (android.os.Build.VERSION.SDK_INT < 26 || ctx.packageManager.canRequestPackageInstalls()) install()
        else warning = "未授权安装，可重新点击安装或取消。"
    }
    when {
        failure.isNotEmpty() -> ReceiveSheet("APK", Receipt.ERROR, failure, translate, close, "重新扫码", rescan)
        path.isEmpty() -> ReceiveSheet("APK", Receipt.BUSY, status, translate, close)
        else -> ReceiveSheet("APK", Receipt.INSTALL, info, translate, { File(path).delete(); close() },
            "安装", action = {
                if (android.os.Build.VERSION.SDK_INT < 26 || ctx.packageManager.canRequestPackageInstalls()) install()
                else runCatching {
                    access.launch(Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + ctx.packageName)))
                }.onFailure { warning = "请在系统设置中允许安装未知应用。" }
            }, hint = warning.ifEmpty { "仅安装来自可信电脑的应用。首次安装需允许此来源。" })
    }
}

private class ReceiptError(message: String) : Exception(message)

@Composable internal fun GameReceipt(
    kind: String, warning: String, translate: (String) -> String, hidden: Boolean = false,
    close: () -> Unit, completed: () -> Unit, receive: suspend ((String) -> Unit) -> String,
) {
    var stage by remember { mutableStateOf(Receipt.CONFIRM) }
    var message by remember { mutableStateOf(warning) }
    if (stage == Receipt.BUSY) LaunchedEffect(Unit) {
        try {
            message = withContext(Dispatchers.IO) { receive { message = it } }
            stage = Receipt.DONE
            completed()
        } catch (e: CancellationException) { throw e }
        catch (e: ReceiptFailure) { message = e.message.orEmpty(); stage = Receipt.ERROR }
        catch (_: Exception) {
            message = "接收失败，请检查网络、游戏版本与目录权限。"
            stage = Receipt.ERROR
        }
    }
    if (!hidden) ReceiveSheet(kind, stage, message, translate, close, "接收",
        action = if (stage != Receipt.CONFIRM) null else ({
            message = "正在接收并校验文件…"
            stage = Receipt.BUSY
        }), cancellable = !message.contains("  100%\n"))
}

internal class ReceiptFailure(message: String) : Exception(message)
