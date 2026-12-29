package com.jdjy.litebox

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Process
import android.provider.OpenableColumns
import android.provider.Settings
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.window.Dialog
import androidx.core.content.FileProvider
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.*
import java.io.File
import java.io.InputStream

internal data class Incoming(val uri: Uri, val name: String, val mime: String)

internal fun incomingFiles(request: Intent): List<Uri> {
    val items = mutableSetOf<Uri>()
    when (request.action) {
        Intent.ACTION_VIEW -> request.data?.let { items.add(it) }
        Intent.ACTION_SEND, Intent.ACTION_SEND_MULTIPLE -> {
            request.clipData?.let { clip ->
                for (i in 0 until clip.itemCount) clip.getItemAt(i).uri?.let { items.add(it) }
            }
            if (items.isEmpty()) {
                if (request.action == Intent.ACTION_SEND_MULTIPLE)
                    request.getParcelableArrayListExtra(Intent.EXTRA_STREAM, Uri::class.java)?.let { items.addAll(it) }
                else request.getParcelableExtra(Intent.EXTRA_STREAM, Uri::class.java)?.let { items.add(it) }
            }
        }
    }
    return items.filter { it.scheme == "content" && !it.authority.isNullOrBlank() }
}

internal fun Context.openIncoming(uri: Uri): InputStream =
    contentResolver.openInputStream(uri) ?: error("来源应用未提供文件内容")

internal fun Context.inspectFile(uri: Uri): Incoming {
    require(uri.authority != "$packageName.share" && uri.userInfo == null)
    // Require a delegated read grant, not ambient storage access.
    require(checkUriPermission(uri, Process.myPid(), Process.myUid(),
        Intent.FLAG_GRANT_READ_URI_PERMISSION) == android.content.pm.PackageManager.PERMISSION_GRANTED)
    val name = runCatching {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
            if (it.moveToFirst()) it.getString(0) else null
        }
    }.getOrNull()?.takeIf { it.isNotBlank() } ?: uri.lastPathSegment?.substringAfterLast('/') ?: "分享文件"
    val mime = contentResolver.getType(uri)
    val inferred = android.webkit.MimeTypeMap.getSingleton()
        .getMimeTypeFromExtension(name.substringAfterLast('.', "").lowercase())
    return Incoming(uri, name, mime?.takeUnless { it == "application/octet-stream" || it == "*/*" }
        ?: inferred.orEmpty())
}

@Composable
internal fun FilesActivity.IncomingDialog(files: List<Incoming>, dir: File, choose: () -> Unit,
                                          save: () -> Unit, install: () -> Unit, view: (Viewed) -> Unit) {
    val item = files.singleOrNull()
    Dialog(choose) {
        Column(Modifier.verticalScroll(rememberScrollState())) {
            CardBox {
                Label(if (intent.action == Intent.ACTION_VIEW) "打开文件" else "接收文件", 18, ink, true)
                files.take(6).forEach { Label(it.name, 14, accent, literal = true) }
                if (files.size > 6) Label("共 " + files.size + " 项", 14, sub)
                if (item != null) {
                    when {
                        isApk(item.name) || item.mime == "application/vnd.android.package-archive" ->
                            Action("安装应用", true, install)
                        isText(item.name, item.mime) || Viewed(item.name, item.uri, item.mime).media ->
                            Action(if (isText(item.name, item.mime)) "查看与编辑" else "播放或查看", true) {
                                view(Viewed(item.name, item.uri, item.mime))
                            }
                    }
                }
                Label("保存到 " + dir.path, 13, sub, literal = true)
                Action("保存副本", true, save)
                Action("选择其他目录", click = choose)
            }
        }
    }
}

internal class ApkInstaller(private val host: ComponentActivity) {
    private var preparing = false
    private var pending: File? = null
    private val access = host.registerForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        val apk = pending ?: return@registerForActivityResult
        pending = null
        if (host.packageManager.canRequestPackageInstalls()) launch(apk)
        else message("未开启安装权限，可再次点击安装包重试")
    }

    private fun message(text: String) = Toast.makeText(host, text, Toast.LENGTH_LONG).show()

    fun prepare(open: () -> InputStream) {
        if (preparing) return
        preparing = true
        host.lifecycleScope.launch {
            try {
                val file = withContext(Dispatchers.IO) {
                    val dir = File(host.cacheDir, "received-apks/files").apply { mkdirs() }
                    dir.listFiles()?.filter { System.currentTimeMillis() - it.lastModified() > 86400000L }
                        ?.forEach { it.delete() }
                    // A private .apk snapshot also handles download suffixes such as .apk.1.
                    val file = File.createTempFile("install-", ".apk", dir)
                    try {
                        open().use { input -> file.outputStream().use { input.copyTo(it, 65536) } }
                        check(host.packageManager.getPackageArchiveInfo(file.path, 0) != null) { "安装包无效或不完整" }
                        file
                    } catch (e: Exception) {
                        file.delete()
                        throw e
                    }
                }
                if (host.packageManager.canRequestPackageInstalls()) launch(file)
                else {
                    pending = file
                    message("请允许汽水盒子安装应用，返回后继续")
                    access.launch(Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + host.packageName)))
                }
            } catch (e: Exception) {
                if (e is CancellationException) throw e
                message(e.message ?: "无法读取安装包")
            } finally {
                preparing = false
            }
        }
    }

    private fun launch(file: File) {
        runCatching {
            val uri = FileProvider.getUriForFile(host, host.packageName + ".share", file)
            val request = Intent(Intent.ACTION_VIEW).setDataAndType(uri, "application/vnd.android.package-archive")
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            val installer = host.packageManager.queryIntentActivities(request, android.content.pm.PackageManager.MATCH_SYSTEM_ONLY)
                .firstOrNull { it.activityInfo.packageName != host.packageName } ?: error("未找到系统安装程序")
            host.startActivity(request.setClassName(installer.activityInfo.packageName, installer.activityInfo.name))
        }.onFailure { message("无法启动系统安装程序，请检查系统安装权限") }
    }
}
