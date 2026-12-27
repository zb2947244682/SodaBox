package com.jdjy.download

import com.jdjy.feedback.LocalGameColors
import android.content.Intent
import android.net.Uri
import android.provider.DocumentsContract as D
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.unit.*
import androidx.compose.ui.window.Dialog
import kotlinx.coroutines.*

@Composable
internal fun MigrationDialog(
    restore: Boolean, defaultPath: String, configured: Map<String, Uri>,
    blocked: () -> Boolean, activate: (Uri) -> Unit, done: (Uri?) -> Unit
) {
    val ctx = LocalContext.current
    val cr = ctx.contentResolver
    val scope = rememberCoroutineScope()
    val platform = if(defaultPath.endsWith("/NDS")) "NDS" else "GBA"
    val all = defaultPath == GAME_ROOT
    var old by rememberSaveable { mutableStateOf<Uri?>(null) }
    var target by rememberSaveable { mutableStateOf(if (restore) cr.persistedUriPermissions.firstOrNull {
        it.isReadPermission && it.isWritePermission && it.uri.authority == STORAGE && D.isTreeUri(it.uri) &&
            D.getTreeDocumentId(it.uri) == "primary:$defaultPath"
    }?.uri else null) }
    var pickingSource by rememberSaveable { mutableStateOf(false) }
    var message by remember { mutableStateOf("") }
    var running by remember { mutableStateOf(false) }
    var success by remember { mutableStateOf(false) }
    val sources = old?.let { mapOf((if (all) "GBA" else "") to it) } ?: configured
    val flags = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
        val uri = result.data?.data ?: return@rememberLauncherForActivityResult
        if (result.resultCode != android.app.Activity.RESULT_OK) return@rememberLauncherForActivityResult
        runCatching {
            require(uri.authority == STORAGE && D.isTreeUri(uri)) { "请选择手机上的本地目录" }
            if (restore && !pickingSource) require(uri.storageId() == "primary:$defaultPath") {
                "请选择内部存储 / $defaultPath，缺少文件夹时请先新建。"
            }
            cr.takePersistableUriPermission(uri, flags)
            if (pickingSource) old = uri else target = uri
            message = ""
        }.onFailure { message = it.message ?: "授权失败" }
    }
    fun pick(source: Boolean) {
        pickingSource = source
        picker.launch(Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
            .putExtra(Intent.EXTRA_LOCAL_ONLY, true)
            .putExtra(D.EXTRA_INITIAL_URI, gameStart(if (source) platform else defaultPath))
            .addFlags(flags or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION))
    }
    fun close() { if (!running) done(if (success) target else null) }
    Dialog(onDismissRequest = { close() }) {
        com.jdjy.controller.GuardTvDialog()
        Column(Modifier.fillMaxWidth().background(LocalGameColors.current?.surface ?: Color(0xff18263c), RoundedCornerShape(20.dp))
            .verticalScroll(rememberScrollState()).padding(20.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            @Composable fun line(text: String, action: (() -> Unit)? = null) {
                BasicText(com.jdjy.feedback.uiText(text), if (action == null) Modifier else Modifier.fillMaxWidth().clickable(onClick = action)
                    .padding(vertical = 9.dp), style = TextStyle(color = if (action == null) LocalGameColors.current?.text ?: Color.White else
                    LocalGameColors.current?.accent ?: Color(0xff85caff), fontSize = 16.sp, lineHeight = 23.sp))
            }
            line(if (restore) "存储路径还原" else "目录迁移")
            if (!success && !running) {
                for ((sub, src) in sources) line("原目录  " + src.storageLabel() + if (sub.isEmpty()) "" else " → $sub")
                if (configured.isEmpty()) line("选择旧 $platform 游戏目录") { pick(true) }
                val dest = target
                if (dest != null) line("新目录  " + dest.storageLabel())
                if (dest == null || !restore) line(if (restore) "授权默认目录 /$defaultPath" else "选择新目录") { pick(false) }
                if (dest == null) line("默认位置为内部存储 / $defaultPath。若不存在，请在系统选择器中逐级新建。")
                line("将移动原目录内的全部文件及子目录。请关闭其他模拟器、暂停文件操作并保持本页打开。校验一致后删除原文件，内容不同的同名文件不会覆盖。")
                val alreadyDefault = dest != null && sources.size == 1 &&
                    sources[""]?.storageId() == dest.storageId() && sources[""]?.authority == dest.authority
                if (alreadyDefault) line("当前已使用该目录，无需迁移。")
                if (dest != null && !alreadyDefault) line(if (sources.isEmpty()) "仅设置目录" else "确认迁移") {
                    if (blocked()) message = "请先完成下载或其他文件操作"
                    else {
                        running = true
                        message = "正在检查目录…"
                        scope.launch {
                            try {
                                message = ctx.moveLibrary(sources, dest, { text -> scope.launch { if (running) message = text } }, activate)
                                success = true
                            } catch (e: Exception) {
                                message = "迁移未完成，原文件已保留。" + (e.message ?: "请检查授权和可用空间。")
                            } finally { running = false }
                        }
                    }
                }
            }
            if (message.isNotEmpty()) line(message)
            if (!running) line(if (success) "完成" else "取消") { close() }
        }
    }
}

