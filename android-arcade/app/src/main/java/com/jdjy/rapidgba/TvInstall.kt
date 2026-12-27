package com.jdjy.rapidgba

import android.content.Intent
import android.net.Uri
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.StartActivityForResult
import androidx.compose.runtime.*
import androidx.compose.ui.platform.LocalContext
import androidx.core.content.FileProvider
import java.io.File

@Composable
internal fun TvInstall(file: File, info: String, finish: (String) -> Unit) {
    val ctx = LocalContext.current
    var warning by remember { mutableStateOf("") }
    fun install() {
        runCatching {
            val uri = FileProvider.getUriForFile(ctx, ctx.packageName + ".share", file)
            ctx.startActivity(Intent(Intent.ACTION_VIEW)
                .setDataAndType(uri, "application/vnd.android.package-archive")
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION))
        }.onSuccess { finish("已打开系统安装器") }
            .onFailure { warning = "无法打开安装器，请检查电视系统是否支持安装 APK。" }
    }
    val access = rememberLauncherForActivityResult(StartActivityForResult()) {
        if (android.os.Build.VERSION.SDK_INT < 26 || ctx.packageManager.canRequestPackageInstalls()) install()
        else warning = "尚未允许安装，请在电视设置中允许本应用安装未知来源应用。"
    }
    Label(info, 16, ink)
    Label(warning.ifEmpty { "仅安装来源可信的 APK。系统将再次确认。" }, 14, accent)
    TvButton("取消并删除安装包", true) { file.delete(); finish("") }
    TvButton("打开系统安装器") {
        if (android.os.Build.VERSION.SDK_INT < 26 || ctx.packageManager.canRequestPackageInstalls()) install()
        else runCatching {
            access.launch(Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + ctx.packageName)))
        }.onFailure { warning = "请从电视设置中允许本应用安装未知来源应用。" }
    }
}
