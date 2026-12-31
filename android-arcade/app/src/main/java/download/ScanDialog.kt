package com.jdjy.scan

import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.OpenDocumentTree
import androidx.activity.result.contract.ActivityResultContracts.StartActivityForResult
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.jdjy.arcade.LocalPlatform
import androidx.activity.result.contract.ActivityResultContracts.RequestPermission
import android.Manifest.permission.READ_EXTERNAL_STORAGE
import com.zui.compose.ZuiWrap
import kotlinx.coroutines.*

private fun android.content.Context.hasStorageAccess() =
    if(Build.VERSION.SDK_INT>=30) Environment.isExternalStorageManager()
    else checkSelfPermission(READ_EXTERNAL_STORAGE)==android.content.pm.PackageManager.PERMISSION_GRANTED

@Composable
private fun rememberStorageAccess(done: (Boolean) -> Unit): () -> Unit {
    val ctx = LocalContext.current
    val legacy=rememberLauncherForActivityResult(RequestPermission()) { done(it) }
    val launcher = rememberLauncherForActivityResult(StartActivityForResult()) { done(ctx.hasStorageAccess()) }
    return {
        if (ctx.hasStorageAccess()) done(true)
        else if(Build.VERSION.SDK_INT<30) legacy.launch(READ_EXTERNAL_STORAGE)
        else try {
            launcher.launch(Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                Uri.parse("package:${ctx.packageName}")))
        } catch (_: Exception) {
            try { launcher.launch(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)) }
            catch (_: Exception) { done(false) }
        }
    }
}

@Composable
internal fun StorageWelcome(needFolder: Boolean, error: String, choose: () -> Unit) {
    val ctx=LocalContext.current
    val prefs = ctx.getSharedPreferences("library", 0)
    var ask by rememberSaveable { mutableStateOf(Build.VERSION.SDK_INT >= 30 &&
        !ctx.hasStorageAccess() && !prefs.getBoolean("storageExplained", false)) }
    var waiting by rememberSaveable { mutableStateOf(false) }
    val request = rememberStorageAccess {
        waiting = false
        ask = false
        prefs.edit().putBoolean("storageExplained", true).apply()
        if (needFolder) choose()
    }
    if (!waiting && (ask || needFolder)) ConsoleDialog(onDismissRequest = {}) {
        ConsolePanel {
            Label(if (needFolder) "先设置游戏目录" else "扫描设备上的游戏", 21, ink, true)
            if (ask) {
                Label("点「确定」打开系统设置，开启「所有文件访问权限」后返回。")
                Label("此权限可读写共享存储，用于查找 $scanPlatform 和 ZIP。不开启也能使用已授权的文件夹。", 14, sub)
            }
            if (needFolder) {
                Label("游戏、存档和录像都会保存在这里。", 15, sub)
                Label("内部存储 / EGAME / $scanPlatform", 17, accent, true)
                Label("在接下来的目录选择窗口，点「使用此文件夹」，再点「允许」。")
                Label("如果没有这个目录，请依次新建 EGAME 和 $scanPlatform，或选择已有游戏目录。", 14, sub)
                if (error.isNotEmpty()) Label(error, 14, accent)
            }
            MenuAction("确定", true) {
                if (ask) { waiting = true; request() } else choose()
            }
        }
    }
}

@Composable
internal fun GameScanDialog(destination: Uri, platform: LocalPlatform?=null, close: (Boolean) -> Unit) {
    val ctx = LocalContext.current
    val scope = rememberCoroutineScope()
    var job by remember { mutableStateOf<Job?>(null) }
    var result by remember { mutableStateOf<ScanResult?>(null) }
    var selection by remember { mutableStateOf(emptySet<ScanFile>()) }
    var confirmingDelete by remember { mutableStateOf(false) }
    var deleting by remember { mutableStateOf(false) }
    var remove by remember { mutableStateOf(false) }
    var status by remember { mutableStateOf("") }
    var question by remember { mutableStateOf<Pair<String, CompletableDeferred<Boolean>>?>(null) }
    var report by remember { mutableStateOf<List<String>?>(null) }
    var imported by remember { mutableIntStateOf(0) }
    var deleted by remember { mutableIntStateOf(0) }
    val excluded = remember(destination) { ctx.libraryTrees(destination) }
    val formats=platform?.extensions?.joinToString("、") { it.uppercase() } ?: "GBA、ZIP"
    val accept:(String)->Boolean = { name ->
        val suffix=name.substringAfterLast('.', "").lowercase()
        if(platform==null) suffix=="gba" || suffix=="zip" else suffix in platform.extensions
    }

    fun scan(source: Uri?) {
        status = "正在扫描…"
        result = null
        selection = emptySet()
        remove = false
        job = scope.launch {
            try {
                result = withContext(Dispatchers.IO) {
                    val progress: (String) -> Unit = { status = it }
                    val scan = if (source != null) scanDocuments(ctx, source, excluded, accept, progress)
                    else if (ctx.hasStorageAccess()) ctx.scanStorage(destination, accept, progress)
                    else error("Access denied")
                    scan.copy(files = scan.files.sortedBy { it.name.lowercase() })
                }
                status = ""
            } catch (e: CancellationException) { throw e }
            catch (_: Exception) { status = "扫描失败，请检查权限或换一个文件夹。" }
            finally { job = null }
        }
    }
    val request = rememberStorageAccess { granted ->
        if (granted) scan(null) else status = "未获得存储访问权限，可选择指定文件夹。"
    }
    val folder = rememberLauncherForActivityResult(OpenDocumentTree()) { it?.let(::scan) }

    fun start(deleteOnly: Boolean = false) {
        confirmingDelete = false
        deleting = deleteOnly
        val files = result!!.files.filter { it in selection }
        val failures = mutableListOf<String>()
        job = scope.launch {
            try {
                for ((index, file) in files.withIndex()) {
                    ensureActive()
                    status = "${index+1} / ${files.size} · ${file.name}"
                    try {
                        if (deleteOnly) {
                            if (withContext(Dispatchers.IO) { ctx.deleteScanned(destination, file) }) deleted++
                            else failures += file.location + "/" + file.name
                            continue
                        }
                        val removed = withContext(Dispatchers.IO) {
                            val confirm:suspend (String)->Boolean = { name ->
                                withContext(Dispatchers.Main.immediate) {
                                    val reply = CompletableDeferred<Boolean>()
                                    question = name to reply
                                    try { reply.await() } finally { question = null }
                                }
                            }
                            if(platform==null) ctx.importScanned(destination,file,remove,confirm)
                            else {
                                platform.importFile(ctx,destination,file.uri,confirm)
                                false
                            }
                        }
                        imported++
                        if (removed) deleted++
                    } catch (e: CancellationException) { throw e }
                    catch (_: Exception) { failures += file.location + "/" + file.name }
                }
            } finally {
                job = null
                report = failures
            }
        }
    }

    ConsoleDialog(onDismissRequest = { if (confirmingDelete) confirmingDelete = false else if (job == null) close(imported > 0) }) {
        ConsolePanel {
            val prompt = question
            val list = result
            val failed = report
            Label("扫描游戏", 20, ink, true)
            when {
                confirmingDelete -> {
                    Label("确认删除所选的 ${selection.size} 个文件？", 17, danger, true)
                    Label("只删除下列源文件，不会导入。ZIP 将整包删除，操作无法撤销。", 14, sub)
                    LazyColumn(Modifier.heightIn(max = 260.dp)) {
                        items(selection.toList()) { Label(it.location + "/" + it.name, 14, ink, literal = true) }
                    }
                    MenuAction("取消", true) { confirmingDelete = false }
                    MenuAction("确认删除") { start(deleteOnly = true) }
                }
                prompt != null -> {
                    Label(status, 14, sub, literal = true)
                    Label(prompt.first, 16, accent, true, literal = true)
                    Label("游戏库已有同名内容。覆盖会替换同名文件，ZIP 可能包含存档。")
                    MenuAction("跳过", true) { prompt.second.complete(false) }
                    MenuAction("覆盖") { prompt.second.complete(true) }
                }
                job != null -> {
                    Label(if (deleting) "正在删除…" else if (list == null) "正在扫描…" else "正在入库…", 16, accent)
                    Label(status, 14, sub, literal = true)
                    ConsoleAction("停止") { job?.cancel() }
                }
                failed != null -> {
                    Label(if (deleting) "已删除 $deleted 个文件" else "已入库 $imported 个，已删除源文件 $deleted 个")
                    if (!deleting && remove && deleted < imported) Label("部分源文件未能删除，已保留。", 14, sub)
                    if (failed.isNotEmpty()) {
                        Label(if (deleting) "以下文件未删除，请检查权限或重新扫描。" else "以下文件已跳过或导入失败，原件保留。请检查 ZIP 结构、权限和空间。", 14, sub)
                        LazyColumn(Modifier.heightIn(max = 200.dp)) {
                            items(failed) { Label(it, 13, sub, literal = true) }
                        }
                    }
                    MenuAction("完成", true) { close(imported > 0) }
                }
                list != null -> {
                    Label("找到 ${list.files.size} 个文件，已选 ${selection.size} 个", 15, accent)
                    if (list.skipped > 0) Label("部分目录无法访问，已跳过。", 14, sub)
                    if (list.files.isNotEmpty()) {
                        GameCheckBox("全选", selection.size == list.files.size) {
                            selection = if (it) list.files.toSet() else emptySet()
                        }
                        LazyColumn(Modifier.heightIn(max = 240.dp)) {
                            items(list.files, key = { it.uri.toString() }) { file ->
                                GameCheckBox(file.name, file in selection) {
                                    selection = if (it) selection + file else selection - file
                                }
                                Label(file.location, 12, sub, m = Modifier.padding(start = 34.dp, bottom = 6.dp), literal = true)
                            }
                        }
                        if(platform==null) GameCheckBox("成功入库后删除对应的源文件", remove) { remove = it }
                        if (remove) Label("删除无法撤销。ZIP 会整包删除，请确认不再需要原件。", 14, danger)
                        if (selection.isNotEmpty()) MenuAction(if (remove) "入库并删除源文件" else "导入所选游戏", true) { start() }
                        if (platform==null && selection.isNotEmpty()) MenuAction("删除所选文件") { confirmingDelete = true }
                    } else Label("未找到游戏库外的匹配文件。", 14, sub)
                    ZuiWrap {
                        ConsoleAction("重新扫描") { result = null }
                        ConsoleAction("关闭") { close(false) }
                    }
                }
                else -> {
                    Label(formats, 15, accent, literal=true)
                    Label("扫描内部共享存储和可访问的存储卡，自动跳过游戏库，选中后才会导入。", 15, sub)
                    if (status.isNotEmpty()) Label(status, 14, accent)
                    MenuAction("扫描全设备", true) { request() }
                    MenuAction("只扫描指定文件夹") {
                        try { folder.launch(null) }
                        catch (_: Exception) { status = "系统文件选择器不可用" }
                    }
                    ConsoleAction("取消") { close(false) }
                }
            }
        }
    }
}
