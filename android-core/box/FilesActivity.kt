package com.jdjy.litebox

import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.os.Environment
import android.provider.Settings
import android.text.format.Formatter
import android.webkit.MimeTypeMap
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.compose.foundation.*
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.*
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.*
import androidx.compose.ui.window.Dialog
import androidx.core.content.FileProvider
import com.jdjy.flashcast.ui.theme.FlashCastTheme
import com.zui.compose.*
import java.io.File
import java.text.SimpleDateFormat
import java.util.*
import kotlinx.coroutines.*

private data class Entry(val file: File, val folder: Boolean, val size: Long, val time: Long)
private class Pane(start: File) {
    var dir by mutableStateOf(start)
    var entries by mutableStateOf(listOf<Entry>())
    var error by mutableStateOf("")
    var loading by mutableStateOf(true)
    var query by mutableStateOf("")
    val past = mutableListOf<File>()
    val future = mutableListOf<File>()
    val scroll = LazyListState()
    val positions = mutableMapOf<File, Int>()
}

private val shape = RoundedCornerShape(14.dp)
private val mint = Color(0xff49e5ce)

@Composable
private fun Line(text: String, color: Color, size: Int, modifier: Modifier = Modifier, lines: Int = 1) {
    BasicText(text, modifier, style = TextStyle(color = color, fontSize = size.sp, lineHeight = (size + 4).sp),
        maxLines = lines, overflow = TextOverflow.Ellipsis)
}

@Composable
internal fun Chip(text: String, active: Boolean = false, enabled: Boolean = true, click: () -> Unit) {
    Box(Modifier.padding(2.dp).clip(shape).background(if (active) accent.copy(.18f) else Color.Transparent)
        .clickable(enabled = enabled, onClick = click).heightIn(min = 44.dp).padding(horizontal = 10.dp, vertical = 7.dp),
        contentAlignment = Alignment.Center) {
        Line(text, if (!enabled) sub.copy(.4f) else if (active) mint else ink, 14)
    }
}

@Composable
private fun RowScope.FileAction(icon: Lucide, text: String, danger: Boolean = false, click: () -> Unit) {
    val color = if (danger) Color(0xffff98a3) else accent
    Row(Modifier.weight(1f).clip(shape).background(color.copy(.08f)).clickable(onClick = click)
        .heightIn(min = 48.dp).padding(horizontal = 12.dp, vertical = 10.dp), verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(7.dp)) {
        ZuiIcon(icon, null, size = 17.dp, tint = color)
        Line(text, if (danger) color else ink, 14)
    }
}

class FilesActivity : ComponentActivity() {
    private val installer = ApkInstaller(this)
    private val incoming by lazy { incomingFiles(intent) }
    private var granted by mutableStateOf(false)
    private var refresh by mutableIntStateOf(0)
    private val prefs by lazy { getSharedPreferences("file_browser", MODE_PRIVATE) }
    private val root by lazy { Environment.getExternalStorageDirectory().canonicalFile }
    private val ops by lazy { FileOps(root, File(filesDir, "trash-index")) }

    override fun onResume() {
        super.onResume()
        granted = Environment.isExternalStorageManager()
        refresh++
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (intent.action == Intent.ACTION_SEND && intent.type == "text/plain" &&
            !intent.hasExtra(Intent.EXTRA_STREAM) && intent.clipData?.getItemAt(0)?.uri == null &&
            intent.hasExtra(Intent.EXTRA_TEXT)) {
            startActivity(Intent(this, HomeActivity::class.java).setAction(Intent.ACTION_SEND)
                .putExtra(Intent.EXTRA_TEXT, intent.getStringExtra(Intent.EXTRA_TEXT)?.take(4096)))
            finish()
            return
        }
        setContent {
            FlashCastTheme {
                Column(Modifier.fillMaxSize().background(Brush.verticalGradient(
                    listOf(Color(0xff132442), Color(0xff0b1220), Color(0xff0b1220))))
                    .safeDrawingPadding().imePadding()) {
                    if (granted) Browser() else {
                        ToolHeader("文件管理", ::finish) {}
                        Stack {
                            CardBox {
                                Label("访问本机文件", 19, ink, true)
                                Label("双栏浏览、复制、移动和删除需要“所有文件访问权限”。仅在本机处理文件，你可以随时在系统设置中关闭权限。", 14, sub)
                                Action("前往授权", true) {
                                    runCatching {
                                        startActivity(Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                                            Uri.parse("package:$packageName")))
                                    }.onFailure {
                                        runCatching { startActivity(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)) }
                                            .onFailure { toast("请在设置中开启所有文件访问权限") }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    private fun toast(message: String) = Toast.makeText(this, message, Toast.LENGTH_LONG).show()

    private fun sendFiles(files: List<File>, share: Boolean) {
        runCatching {
            val uris = ArrayList(files.map { FileProvider.getUriForFile(this, "$packageName.share", ops.checkPath(it)) })
            val type = if (files.size == 1) MimeTypeMap.getSingleton()
                .getMimeTypeFromExtension(files.first().extension.lowercase()) ?: "*/*" else "*/*"
            val request = when {
                !share -> Intent(Intent.ACTION_VIEW).setDataAndType(uris.first(), type)
                uris.size == 1 -> Intent(Intent.ACTION_SEND).setType(type).putExtra(Intent.EXTRA_STREAM, uris.first())
                else -> Intent(Intent.ACTION_SEND_MULTIPLE).setType(type).putParcelableArrayListExtra(Intent.EXTRA_STREAM, uris)
            }.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            startActivity(Intent.createChooser(request, if (share) "分享文件" else "打开文件")
                .putExtra(Intent.EXTRA_EXCLUDE_COMPONENTS, arrayOf(componentName)))
        }.onFailure { toast("没有可用的应用，或文件无法打开") }
    }

    @Composable
    private fun ColumnScope.Browser() {
        val scope = rememberCoroutineScope()
        val panes = remember { List(2) { index ->
            val path = prefs.getString("dir$index", null)?.let(::File)
            Pane(path?.takeIf { it.isDirectory && runCatching { ops.checkPath(it) }.isSuccess } ?: root)
        } }
        var side by remember { mutableIntStateOf(0) }
        val current = panes[side]
        val other = panes[1 - side]
        var selected by remember { mutableStateOf(emptySet<File>()) }
        var anchor by remember { mutableStateOf<File?>(null) }
        var menu by remember { mutableStateOf("") }
        var input by remember { mutableStateOf("") }
        var busy by remember { mutableStateOf("") }
        var hidden by remember { mutableStateOf(prefs.getBoolean("hidden", true)) }
        var sort by remember { mutableIntStateOf(prefs.getInt("sort", 0)) }
        var marks by remember { mutableStateOf(prefs.getStringSet("marks", emptySet()).orEmpty().toSet()) }
        var hint by remember { mutableStateOf(!prefs.getBoolean("leftSwipeHint", false)) }
        var failure by remember { mutableStateOf("") }
        val legacy = remember(refresh) { ops.hasLegacyTrash() }
        var record by remember { mutableStateOf<Pair<File, File>?>(null) }
        val date = remember { SimpleDateFormat("yy-MM-dd HH:mm", Locale.getDefault()) }
        fun size(bytes: Long) = Formatter.formatShortFileSize(this@FilesActivity, bytes)
        fun clear() { selected = emptySet(); anchor = null }
        fun activate(index: Int) {
            if (side != index) clear()
            side = index
        }
        fun go(index: Int, dir: File, history: Boolean = true) {
            activate(index)
            val p = panes[index]
            clear()
            p.query = ""
            if (dir == p.dir) { refresh++; return }
            if (history) {
                p.past.add(p.dir)
                p.future.clear()
            }
            p.positions[p.dir] = p.scroll.firstVisibleItemIndex
            p.positions.putIfAbsent(dir, 0)
            p.loading = true
            p.entries = emptyList()
            p.dir = dir
            prefs.edit().putString("dir$index", dir.path).apply()
        }
        fun back() {
            when {
                busy.isNotEmpty() -> toast("请等待文件操作完成")
                selected.isNotEmpty() -> clear()
                current.query.isNotEmpty() -> current.query = ""
                current.dir != root -> go(side, current.dir.parentFile!!)
                else -> finish()
            }
        }
        BackHandler { back() }
        fun show(name: String, value: String = "") { menu = name; input = value }
        fun runOp(title: String, work: () -> Unit) {
            menu = ""
            busy = title
            scope.launch {
                try {
                    withContext(Dispatchers.IO) { work() }
                    toast(title + "完成")
                } catch (e: Exception) {
                    if (e is CancellationException) throw e
                    failure = title + "未完成\n" + (e.message ?: "请检查权限和可用空间")
                } finally {
                    clear()
                    busy = ""
                    refresh++
                }
            }
        }
        fun mark(file: File) {
            marks = if (file.path in marks) marks - file.path else marks + file.path
            prefs.edit().putStringSet("marks", marks).apply()
        }
        fun visible(p: Pane) = if (p.query.isBlank()) p.entries else p.entries.filter { it.file.name.contains(p.query, true) }
        val activeRows = visible(current)
        val chosen = selected.toList()
        val first = chosen.firstOrNull()
        val dest = other.dir
        val here = current.dir
        val direction = if (side == 0) "→" else "←"
        val atRoot = here == root
        val available = remember(refresh) { size(root.usableSpace) }
        val allFiles = chosen.isNotEmpty() && current.entries.none { it.folder && it.file in selected }
        for (p in panes) {
            val dir = p.dir
            LaunchedEffect(dir, refresh, hidden, sort) {
                p.loading = true
                val showHidden = hidden
                val order = sort
                val result = withContext(Dispatchers.IO) {
                    runCatching {
                        val byName = compareBy<Entry> { it.file.name.lowercase() }
                        val byField = when (order) {
                            1 -> compareByDescending<Entry> { it.time }
                            2 -> compareByDescending<Entry> { it.size }
                            else -> byName
                        }
                        ops.children(dir).filter { showHidden || !it.name.startsWith(".") }.map {
                            val folder = it.isDirectory
                            Entry(it, folder, if (folder) 0 else it.length(), it.lastModified())
                        }.sortedWith(compareByDescending<Entry> { it.folder }.then(byField).then(byName))
                    }
                }
                p.error = result.exceptionOrNull()?.message.orEmpty()
                p.entries = result.getOrDefault(emptyList())
                p.loading = false
                if (p == panes[side] && selected.isNotEmpty()) {
                    selected = selected.intersect(p.entries.map { it.file }.toSet())
                    if (anchor !in selected) anchor = null
                }
            }
            LaunchedEffect(dir, p.loading) {
                if (!p.loading) p.positions.remove(dir)?.let { p.scroll.scrollToItem(it) }
            }
        }
        var viewer by remember { mutableStateOf<Viewed?>(null) }
        var received by remember { mutableStateOf(emptyList<Incoming>()) }
        var reviewing by remember { mutableStateOf(false) }
        LaunchedEffect(Unit) {
            if (incoming.isNotEmpty()) {
                try {
                    received = withContext(Dispatchers.IO) { incoming.map { inspectFile(it) } }
                    reviewing = true
                } catch (e: Exception) {
                    failure = "无法读取分享的文件，请在来源应用中重新分享。"
                }
            } else if (intent.action in listOf(Intent.ACTION_VIEW, Intent.ACTION_SEND, Intent.ACTION_SEND_MULTIPLE)) {
                failure = "未收到可读取的文件"
            }
        }
        fun saveIncoming() {
            val files = received
            reviewing = false
            received = emptyList()
            runOp("保存") {
                batch(files, { it.name }) { item ->
                    ops.importFile(here, item.name) { openIncoming(item.uri) }
                }
            }
        }
        viewer?.let { item ->
            key(item) {
                Viewer(item, here, ops) {
                    viewer = null
                    refresh++
                }
            }
            return
        }
        if (received.isNotEmpty()) {
            if (reviewing) IncomingDialog(received, here, { reviewing = false }, { saveIncoming() },
                { val uri = received.single().uri; installer.prepare { openIncoming(uri) } },
                { viewer = it })
            else Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp), verticalAlignment = Alignment.CenterVertically) {
                Line("待保存 " + received.size + " 项", mint, 14, Modifier.weight(1f))
                Chip("保存到此处", true) { reviewing = true }
                Chip("取消") { received = emptyList() }
            }
        }
        ToolHeader("文件管理", { if (busy.isEmpty()) finish() }) {
            ZuiButton({ show("查找", current.query) }, variant = ButtonVariant.Ghost, iconOnly = true) {
                ZuiIcon(Lucide.Search, "查找")
            }
            Chip("位置") { show("位置") }
            Chip("更多") { show("更多") }
        }
        Column(Modifier.fillMaxWidth().clickable { show("跳转目录", here.path) }
            .padding(horizontal = 14.dp, vertical = 4.dp)) {
            Line(here.path, accent, 14, lines = 2)
            val dirs = activeRows.count { it.folder }
            Line(if (chosen.isEmpty()) "$dirs 个文件夹 · ${activeRows.size - dirs} 个文件 · 可用 $available"
                else "已选 ${chosen.size} 项 · 再次左滑可连续选择", sub, 12)
        }
        if (hint) {
            Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp), verticalAlignment = Alignment.CenterVertically) {
                Line("左滑选中，再左滑连续选择 · 长按操作", mint, 12, Modifier.weight(1f), 2)
                Chip("知道了") { hint = false; prefs.edit().putBoolean("leftSwipeHint", true).apply() }
            }
        }
        Row(Modifier.fillMaxWidth().weight(1f).padding(horizontal = 10.dp, vertical = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            panes.forEachIndexed { index, p ->
                val active = side == index
                val rows = if (active) activeRows else visible(p)
                val paths = remember(rows) { rows.map { it.file } }
                Column(Modifier.weight(1f).fillMaxHeight().clip(shape).background(panel)
                    .border(1.dp, if (active) accent.copy(.75f) else sub.copy(.12f), shape)) {
                    Row(Modifier.fillMaxWidth().background(if (active) accent.copy(.13f) else Color.Transparent)
                        .clickable { activate(index) }.padding(10.dp), verticalAlignment = Alignment.CenterVertically) {
                        Line(if (p.dir == root) "内部存储" else p.dir.name, if (active) mint else ink, 14, Modifier.weight(1f))
                        Line(if (index == 0) "左" else "右", sub, 11)
                    }
                    if (p.query.isNotEmpty()) Chip("清除筛选 · " + p.query, true) { p.query = ""; clear() }
                    LazyColumn(Modifier.fillMaxSize(), state = p.scroll, contentPadding = PaddingValues(vertical = 6.dp)) {
                        if (p.dir != root) item {
                            Box(Modifier.padding(horizontal = 6.dp, vertical = 3.dp)) { Chip("↑  上级目录", true) { go(index, p.dir.parentFile!!) } }
                        }
                        if (p.loading || rows.isEmpty()) item {
                            Label(when {
                                p.loading -> "读取中…"
                                p.error.isNotEmpty() -> p.error
                                p.query.isNotEmpty() -> "没有匹配项"
                                else -> "空文件夹"
                            }, 13, sub, m = Modifier.padding(14.dp))
                        }
                        if (!p.loading) items(rows, key = { it.file.path }) { entry ->
                            val file = entry.file
                            val checked = active && file in selected
                            FileRow(entry, checked, date.format(Date(entry.time)), if (entry.folder) "" else size(entry.size),
                                swipe = {
                                    activate(index)
                                    selected = rangeSelection(paths, selected, anchor, file)
                                    anchor = file
                                },
                                hold = {
                                    activate(index)
                                    if (file !in selected) selected = selected + file
                                    anchor = file
                                    show("操作")
                                },
                                tap = {
                                    activate(index)
                                    when {
                                        selected.isNotEmpty() -> {
                                            selected = if (file in selected) selected - file else selected + file
                                            if (selected.isEmpty() || anchor == file) anchor = null
                                        }
                                        entry.folder -> go(index, file)
                                        isApk(file.name) -> installer.prepare { file.inputStream() }
                                        file.extension.equals("zip", true) -> {
                                            selected = setOf(file)
                                            show("打开 ZIP")
                                        }
                                        isText(file.name) || file.viewed().media -> viewer = file.viewed()
                                        else -> sendFiles(listOf(file), false)
                                    }
                                })
                        }
                    }
                }
            }
        }
        Row(Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 8.dp).horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.SpaceEvenly, verticalAlignment = Alignment.CenterVertically) {
            if (chosen.isEmpty()) {
                Chip("后退", enabled = current.past.isNotEmpty()) {
                    current.future.add(here); go(side, current.past.removeAt(current.past.lastIndex), false)
                }
                Chip("前进", enabled = current.future.isNotEmpty()) {
                    current.past.add(here); go(side, current.future.removeAt(current.future.lastIndex), false)
                }
                Chip("＋ 新建", true) { show("新建") }
                Chip("切换") { activate(1 - side) }
                Chip("上级", enabled = !atRoot) { go(side, here.parentFile!!) }
            } else {
                Chip("全选") { selected = activeRows.map { it.file }.toSet(); anchor = null }
                Chip("反选") { selected = activeRows.map { it.file }.toSet() - selected; anchor = null }
                Chip("取消") { clear() }
                Chip("操作 $direction", true) { show("操作") }
            }
        }
        if (busy.isNotEmpty()) Dialog({}) { CardBox { Label("正在$busy…", 16, accent) } }
        if (failure.isNotEmpty()) Dialog({ failure = "" }) {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                CardBox {
                    Label(failure, 14, ink, literal = true)
                    Action("知道了", true) { failure = "" }
                }
            }
        }
        if (menu.isEmpty()) return
        Dialog({ menu = "" }) {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                CardBox {
                    Label(if (menu == "操作") first?.name?.takeIf { chosen.size == 1 } ?: "已选 ${chosen.size} 项" else menu,
                        18, ink, true, literal = true)
                    when (menu) {
                        "位置" -> {
                            fun open(f: File) { menu = ""; go(side, f) }
                            SheetAction(Lucide.Folder, "内部存储") { open(root) }
                            for ((name, title) in listOf("Download" to "下载", "Documents" to "文档", "DCIM" to "相机",
                                "Pictures" to "图片", "Movies" to "视频", "Music" to "音乐")) {
                                val f = File(root, name)
                                if (f.isDirectory) Chip(title) { open(f) }
                            }
                            SheetAction(Lucide.Star, if (here.path in marks) "移除当前书签" else "收藏当前目录") { mark(here) }
                            marks.sorted().forEach { path ->
                                Row(verticalAlignment = Alignment.CenterVertically) {
                                    Line(path.removePrefix(root.path).ifEmpty { "内部存储" }, accent, 14,
                                        Modifier.weight(1f).clickable { open(File(path)) }.padding(6.dp), 2)
                                    Chip("移除") { mark(File(path)) }
                                }
                            }
                            if (legacy) SheetAction(Lucide.Folder, "找回旧版文件") { show("回收站") }
                        }
                        "回收站" -> {
                            Label("原路径记录保存在本机应用数据里，卸载或清除应用数据前请先还原需要的文件。", 13, sub)
                            var deleted by remember { mutableStateOf<List<Pair<File, File>>?>(null) }
                            LaunchedEffect(Unit) {
                                deleted = withContext(Dispatchers.IO) { runCatching { ops.deleted() } }
                                    .getOrElse { toast("无法读取回收站"); emptyList() }
                            }
                            Label(if (deleted == null) "读取中…" else if (deleted!!.isEmpty()) "回收站为空" else "选择项目还原或永久删除", 13, sub)
                            deleted?.forEach { item ->
                                Label(item.second.path, 14, accent, m = Modifier.fillMaxWidth().clickable {
                                    record = item; show("回收站项目")
                                }.padding(vertical = 10.dp), literal = true)
                            }
                        }
                        "回收站项目" -> {
                            val item = record!!
                            Label(item.second.path, 14, sub, literal = true)
                            Action("还原到原目录", true) { runOp("还原") { ops.dispose(item.first, true) } }
                            SheetAction(Lucide.Trash2, "永久删除", true) { show("永久删除") }
                        }
                        "永久删除" -> {
                            val item = record!!
                            Label("删除后无法恢复\n" + item.second.path, 14, Color(0xffff98a3))
                            Action("确认永久删除") { runOp("删除") { ops.dispose(item.first, false) } }
                        }
                        "更多" -> {
                            Chip("刷新") { refresh++; menu = "" }
                            Chip("查找当前目录", true) { show("查找", current.query) }
                            Chip("跳转目录") { show("跳转目录", here.path) }
                            Chip("在另一栏打开当前目录") { go(1 - side, here); menu = "" }
                            Chip(if (hidden) "隐藏点开头的文件" else "显示隐藏文件") {
                                hidden = !hidden; prefs.edit().putBoolean("hidden", hidden).apply(); clear(); menu = ""
                            }
                            Label("排序", 13, sub)
                            Row {
                                listOf("名称", "最新", "大小").forEachIndexed { i, title ->
                                    Chip(title, sort == i) {
                                        sort = i; prefs.edit().putInt("sort", i).apply(); clear(); menu = ""
                                    }
                                }
                            }
                            Chip("全选当前列表") { selected = activeRows.map { it.file }.toSet(); menu = "" }
                            Label("左滑选中，再左滑另一项连续选择。单击切换单项，长按打开操作菜单。", 13, sub)
                        }
                        "新建" -> {
                            SheetAction(Lucide.Folder, "新建文件夹") { show("新建文件夹") }
                            SheetAction(Lucide.File, "新建文件") { show("新建文件") }
                        }
                        "打开 ZIP" -> if (first != null) {
                            Label(first.name, 14, sub, literal = true)
                            SheetAction(Lucide.Folder, "解压到另一栏 $direction") { show("解压") }
                            SheetAction(Lucide.File, "用其他应用打开") {
                                menu = ""; clear(); sendFiles(chosen, false)
                            }
                        }
                        "操作" -> if (first != null) {
                            Label("目标 $direction " + dest.path, 13, sub, literal = true)
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                FileAction(Lucide.Copy, "复制 $direction") { show("复制") }
                                FileAction(if (side == 0) Lucide.ArrowRight else Lucide.ArrowLeft, "移动 $direction") { show("移动") }
                            }
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                FileAction(Lucide.Trash2, "删除", true) { show("删除") }
                                if (chosen.size == 1) FileAction(Lucide.Pencil, "重命名") { show("重命名", first.name) }
                                else FileAction(Lucide.Check, "继续多选") { menu = "" }
                            }
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                FileAction(Lucide.Info, "属性") { show("属性") }
                                FileAction(Lucide.File, "压缩 ZIP") { show("压缩 ZIP", first.name + ".zip") }
                            }
                            if (allFiles && chosen.size == 1) {
                                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                    FileAction(Lucide.File, "其他应用") { menu = ""; clear(); sendFiles(chosen, false) }
                                    if (!first.viewed().media && !isApk(first.name))
                                        FileAction(Lucide.Pencil, "文本编辑") { menu = ""; clear(); viewer = first.viewed() }
                                }
                            }
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                if (allFiles) FileAction(Lucide.ArrowRight, "分享") { menu = ""; sendFiles(chosen, true) }
                                if (chosen.size == 1 && allFiles && first.extension.equals("zip", true))
                                    FileAction(Lucide.Folder, "解压 $direction") { show("解压") }
                                if (chosen.size == 1 && first.isDirectory) {
                                    FileAction(Lucide.Star, if (first.path in marks) "移除书签" else "添加书签") { mark(first); menu = "" }
                                    FileAction(Lucide.Folder, "另一栏打开") { menu = ""; go(1 - side, first) }
                                }
                            }
                        }
                        "复制", "移动", "解压" -> {
                            val op = menu
                            Label("已选 ${chosen.size} 项\n从  ${here.path}\n到  ${dest.path}", 14, sub, literal = true)
                            if (here == dest && op != "解压") Label("两栏目录相同，请先在另一栏打开目标目录。", 14, accent)
                            else Action("确认$op", true) {
                                runOp(op) {
                                    if (op == "解压") ops.unzip(chosen.single(), dest)
                                    else ops.transfer(chosen, dest, op == "移动")
                                }
                            }
                        }
                        "属性", "删除" -> {
                            var stats by remember(chosen) { mutableStateOf("统计中…") }
                            LaunchedEffect(chosen) {
                                stats = withContext(Dispatchers.IO) {
                                    runCatching { ops.stats(chosen) }.getOrDefault("部分项目无法读取")
                                }
                            }
                            if (chosen.size == 1 && first != null) {
                                Label(first.path, 14, sub, literal = true)
                                Label("修改时间  " + date.format(Date(first.lastModified())), 13, sub)
                                if (menu == "属性") {
                                    Label("权限  " + (if (first.canRead()) "可读" else "不可读") + " · " +
                                        (if (first.canWrite()) "可写" else "不可写"), 13, sub)
                                    val data by produceState("读取中…", first) {
                                        value = withContext(Dispatchers.IO) {
                                            if (first.isDirectory) "类型  文件夹" else metadata(first.viewed()).ifBlank { "类型  文件" }
                                        }
                                    }
                                    Label(data, 14, ink, literal = true)
                                }
                            } else Label("已选 ${chosen.size} 项", 14, sub)
                            Label(stats, 14, ink)
                            if (menu == "删除") {
                                Label("将永久删除所选项目及其全部内容，删除后无法恢复。", 14, Color(0xffff98a3))
                                Action("确认永久删除") { runOp("删除") { ops.deleteAll(chosen) } }
                            }
                        }
                        else -> {
                            val op = menu
                            BasicTextField(input, { input = it }, Modifier.fillMaxWidth().background(Color(0xff0b1220), shape)
                                .padding(14.dp), singleLine = true, textStyle = TextStyle(color = ink, fontSize = 16.sp),
                                cursorBrush = SolidColor(accent))
                            Label(when (op) {
                                "查找" -> "输入名称关键字，留空显示全部"
                                "跳转目录" -> "请输入内部存储下的完整目录路径"
                                else -> here.path
                            }, 13, sub)
                            Action("确定", true) {
                                val value = input
                                when (op) {
                                    "查找" -> { clear(); current.query = value; menu = ""; scope.launch { current.scroll.scrollToItem(0) } }
                                    "跳转目录" -> {
                                        val f = File(value)
                                        if (runCatching { ops.checkPath(f).isDirectory }.getOrDefault(false)) {
                                            go(side, f); menu = ""
                                        } else toast("目录不可访问")
                                    }
                                    else -> if (value.isBlank()) toast("请输入名称") else runOp(op) {
                                        when (op) {
                                            "压缩 ZIP" -> ops.zip(chosen, value)
                                            "重命名" -> ops.rename(chosen.single(), value)
                                            else -> ops.create(here, value, op == "新建文件夹")
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Chip(if (menu == "属性") "关闭" else "取消") { menu = "" }
                }
            }
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun FileRow(entry: Entry, checked: Boolean, date: String, size: String,
                    swipe: () -> Unit, hold: () -> Unit, tap: () -> Unit) {
    val onSwipe by rememberUpdatedState(swipe)
    Row(Modifier.fillMaxWidth().background(if (checked) accent.copy(.24f) else Color.Transparent)
        .pointerInput(entry.file) {
            var dx = 0f
            val minimum = 24.dp.toPx()
            detectHorizontalDragGestures(onDragStart = { dx = 0f }, onDragEnd = {
                if (dx <= -minimum) onSwipe()
            }) { change, delta -> change.consume(); dx += delta }
        }.combinedClickable(onClick = tap, onLongClick = hold)
        .padding(horizontal = 10.dp, vertical = 11.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(7.dp)) {
        if (checked) Line("✓", mint, 18, Modifier.width(21.dp))
        else ZuiIcon(if (entry.folder) Lucide.Folder else Lucide.File, null, size = 21.dp,
            tint = if (entry.folder) Color(0xffffcc78) else accent)
        Column(Modifier.weight(1f)) {
            Line(entry.file.name, if (checked) mint else ink, 14, lines = 2)
            Line(if (size.isEmpty()) date else "$date · $size", sub, 10, lines = 2)
        }
    }
}
