package com.jdjy.litebox

import android.content.Intent
import android.net.Uri
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import com.jdjy.download.*
import java.io.File

internal class NdsDownloadService : GameDownloadService(queue) {
    companion object { val queue=Downloads(7320) }
    override val home=NdsActivity::class.java
    override val limit = 4L shl 30
    override suspend fun prepareDownload(src: File, name: String): File {
        val zip = src.inputStream().use { it.read() == 80 && it.read() == 75 && it.read() == 3 && it.read() == 4 }
        val target = if (zip) "package.zip" else if (name.endsWith(".nds", true)) name else "$name.nds"
        if (!zip && (!validTitle(target) || src.length() > 512L shl 20)) throw InvalidGame("NDS 文件名或大小超出限制")
        return File(src.parentFile, target).also {
            if (!src.renameTo(it)) throw InvalidGame("无法暂存下载文件")
        }
    }
    override fun formats(platform:String)=setOf("nds")
    override suspend fun save(intent:Intent,game:File):String =
        dsImport(requireNotNull(intent.data), Uri.fromFile(game), game.extension == "zip", confirm = ::confirmOverwrite)
}

@Composable
internal fun ComponentActivity.GameDownloadPanel(
    queue:Downloads, service:Class<*>, platform:String, tree:Uri?,
    target:String?, close:()->Unit, result:(String,Boolean)->Unit
) {
    val state by queue.status.collectAsState()
    val ask=rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()){}
    fun start(request:Intent) {
        try {
            startForegroundService(request.setData(tree).putExtra("platform",platform))
            if(checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS)!=android.content.pm.PackageManager.PERMISSION_GRANTED)
                ask.launch(android.Manifest.permission.POST_NOTIFICATIONS)
        } catch(_:Exception){Toast.makeText(this,com.jdjy.feedback.uiText("无法启动下载，请回到前台重试"),Toast.LENGTH_LONG).show()}
    }
    val local=rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if(uri!=null) {
            close()
            start(Intent(this@GameDownloadPanel,service).putExtra("local",uri))
        }
    }
    LaunchedEffect(state.result) {
        if(state.result.isNotEmpty()){
            result(state.result,state.success)
            queue.consume(state)
        }
    }
    val question = state.question
    if (question != null) {
        ConsoleDialog(onDismissRequest = { question.second.complete(false) }) {
            ConsolePanel {
                Label(question.first, 17, ink, true, literal = true)
                Label("游戏库已有同名内容。覆盖会替换同名文件，ZIP 可能包含存档。")
                MenuAction("取消") { question.second.complete(false) }
                MenuAction("覆盖") { question.second.complete(true) }
            }
        }
    } else if(state.progress.isNotEmpty()) {
        ConsoleDialog(onDismissRequest={}) {
            ConsolePanel {
                Label(state.progress,16,ink,true)
                if(state.cancellable) MenuAction("取消下载"){queue.cancel()}
            }
        }
    } else if(target!=null) {
        val origin=originKey(platform,tree,target)
        var link by remember(origin) {mutableStateOf(gameSources().getString(origin,"").orEmpty())}
        ConsoleDialog(onDismissRequest=close) {
            ConsolePanel {
                Label(if(target.isBlank())"从链接下载" else "从原始URL更新",18,ink,true)
                Label(if(target.isBlank())"输入游戏或单游戏 ZIP 直链。建议使用 HTTPS。" else "更新 $target，成功后记住新地址。",14,sub)
                com.zui.compose.ZuiInput(link,{link=it},Modifier.fillMaxWidth(),placeholder="https://…")
                if(link.isNotBlank()) MenuAction(if(target.isEmpty())"下载" else "更新",true) {
                    close()
                    start(Intent(this@GameDownloadPanel,service).putExtra("url",link.trim()).putExtra("target",target.ifEmpty { null }))
                }
                if(target.isBlank() && platform!="arcade")MenuAction("从本地 ZIP 导入游戏与存档"){local.launch(arrayOf("application/zip","application/x-zip-compressed","application/octet-stream"))}
                MenuAction("取消",false,close)
            }
        }
    }
}
