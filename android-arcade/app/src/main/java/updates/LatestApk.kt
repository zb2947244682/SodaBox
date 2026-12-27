package com.jdjy.updates

import android.app.DownloadManager
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.provider.Settings
import android.widget.Toast
import androidx.core.content.FileProvider
import androidx.lifecycle.lifecycleScope
import java.io.File
import kotlinx.coroutines.*

// The system owns the transfer. Reconnect after rotation, backgrounding or process death.
internal class LatestApk(private val host: androidx.activity.ComponentActivity) {
    val caption = androidx.compose.runtime.mutableStateOf("下载最新版")
    private val manager by lazy { host.getSystemService(DownloadManager::class.java)!! }
    private val prefs by lazy { host.getSharedPreferences("app-update", 0) }
    private val file get() = File(host.cacheDir, "received-apks/latest.apk")
    private var observer: Job? = null

    private fun hint(text: String) = Toast.makeText(host, text, Toast.LENGTH_LONG).show()

    fun start() {
        if (prefs.contains("id")) {
            hint("正在后台下载，请稍候")
            resume()
            return
        }
        runCatching {
            val name = when (host.packageName.removeSuffix(".debug")) {
                "com.jdjy.rapidgba" -> "汽水游戏厅.apk"
                "com.jdjy.litebox" -> "汽水盒子.apk"
                else -> error("未知应用")
            }
            val uri = Uri.parse("http://8.141.5.105/downloads/").buildUpon().appendPath(name).build()
            val request = DownloadManager.Request(uri)
                // The legacy download path must also work for clients installed before the rename.
                .setTitle(if(host.packageName.removeSuffix(".debug")=="com.jdjy.rapidgba")
                    host.applicationInfo.loadLabel(host.packageManager).toString()+".apk" else name)
                .setDescription("返回应用后自动打开系统安装器")
                .setNotificationVisibility(DownloadManager.Request.VISIBILITY_VISIBLE)
                .setDestinationInExternalFilesDir(host, null, "update-${System.currentTimeMillis()}.part")
            val id = manager.enqueue(request)
            prefs.edit().putLong("id", id).apply()
            hint("已开始后台下载，新版校验通过后将打开系统安装器")
            resume()
        }.onFailure { hint("无法启动下载，请检查系统下载管理器和存储空间") }
    }

    fun pause() {
        observer?.cancel()
        observer = null
    }

    fun resume() {
        if (observer?.isActive == true) return
        if (prefs.getBoolean("install", false)) {
            prefs.edit().remove("install").apply()
            if (android.os.Build.VERSION.SDK_INT < 26 || host.packageManager.canRequestPackageInstalls()) install() else hint("未授权安装，可稍后重试")
            return
        }
        val id = prefs.getLong("id", -1)
        if (id < 0) return
        caption.value = "正在连接…"
        observer = host.lifecycleScope.launch {
            try {
                var lastBytes = -1L
                var lastTime = 0L
                var speed = "测速中"
                while (true) {
                    val progress = withContext(Dispatchers.IO) {
                        manager.query(DownloadManager.Query().setFilterById(id))?.use {
                            if (!it.moveToFirst()) return@use null
                            Triple(
                                it.getInt(it.getColumnIndexOrThrow(DownloadManager.COLUMN_STATUS)),
                                it.getLong(it.getColumnIndexOrThrow(DownloadManager.COLUMN_BYTES_DOWNLOADED_SO_FAR)),
                                it.getLong(it.getColumnIndexOrThrow(DownloadManager.COLUMN_TOTAL_SIZE_BYTES)),
                            )
                        }
                    }
                    val (status, bytes, total) = progress ?: error("missing")
                    if (status == DownloadManager.STATUS_SUCCESSFUL) break
                    if (status == DownloadManager.STATUS_FAILED) error("download")
                    val now = android.os.SystemClock.elapsedRealtime()
                    if (lastBytes < 0 || bytes < lastBytes || status == DownloadManager.STATUS_PAUSED) {
                        lastBytes = bytes
                        lastTime = now
                        speed = "测速中"
                    } else if (now - lastTime >= 1000) {
                        val rate = (bytes - lastBytes) * 1000.0 / (now - lastTime)
                        speed = if (rate >= 1048576) "%.1f MiB/s".format(rate / 1048576)
                                else "%.0f KiB/s".format(rate / 1024)
                        lastTime = now
                        lastBytes = bytes
                    }
                    caption.value = when {
                        status == DownloadManager.STATUS_PAUSED -> "等待网络恢复"
                        total > 0 -> "下载中  " + (bytes * 100 / total).coerceIn(0, 100) + "% · $speed"
                        else -> "已下载 " + bytes / 1024 + " KiB · $speed"
                    }
                    delay(350)
                }
                caption.value = "正在校验安装包…"
                val newer = withContext(Dispatchers.IO) { verify(id) }
                clear(id)
                when {
                    !newer -> hint("当前版本已是最新版或高于下载版本")
                    android.os.Build.VERSION.SDK_INT < 26 || host.packageManager.canRequestPackageInstalls() -> install()
                    else -> runCatching {
                        prefs.edit().putBoolean("install", true).apply()
                        host.startActivity(Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                            Uri.parse("package:" + host.packageName)))
                    }.onFailure {
                        prefs.edit().remove("install").apply()
                        hint("请在系统设置中允许本应用安装未知应用")
                    }
                }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                clear(id)
                hint("下载失败或安装包校验未通过，请检查网络和可用空间后重试")
            }
        }
    }

    private fun clear(id: Long) {
        caption.value = "下载最新版"
        prefs.edit().remove("id").apply()
        host.lifecycleScope.launch(Dispatchers.IO) { runCatching { manager.remove(id) } }
    }

    @Suppress("DEPRECATION")
    @Synchronized
    private fun verify(id: Long): Boolean {
        file.parentFile!!.mkdirs()
        android.os.ParcelFileDescriptor.AutoCloseInputStream(manager.openDownloadedFile(id)).use { input ->
            require(input.channel.size() in 1L..268435456L)
            file.outputStream().use { input.copyTo(it) }
        }
        val pm = host.packageManager
        val current = pm.getPackageInfo(host.packageName, PackageManager.GET_SIGNATURES)
        val apk = requireNotNull(pm.getPackageArchiveInfo(file.path, PackageManager.GET_SIGNATURES))
        require(apk.packageName == host.packageName && !apk.signatures.isNullOrEmpty() &&
            apk.signatures!!.toSet() == current.signatures!!.toSet())
        return apk.versionCode > current.versionCode
    }

    private fun install() {
        runCatching {
            val uri = FileProvider.getUriForFile(host, host.packageName + ".share", file)
            host.startActivity(Intent(Intent.ACTION_VIEW)
                .setDataAndType(uri, "application/vnd.android.package-archive")
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION))
        }.onFailure { hint("无法打开安装器，请重新下载或检查安装权限") }
    }
}
