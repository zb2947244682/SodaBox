package com.jdjy.arcade

import com.jdjy.theme.themeBackground
import com.jdjy.stream.receiveGame

import android.content.*
import android.net.Uri
import android.os.*
import android.provider.DocumentsContract as Docs
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.foundation.layout.*
import androidx.compose.ui.Modifier
import androidx.compose.foundation.background
import androidx.compose.ui.unit.dp
import androidx.compose.ui.platform.LocalContext
import com.jdjy.rapidgba.*
import kotlinx.coroutines.*
import java.io.File

internal val LocalRootPicker = staticCompositionLocalOf<() -> Unit> { {} }
internal fun Context.shelf(id: String) = getSharedPreferences(if(id=="gba") "library" else "shelf.$id",0)
internal fun Context.arcadeRoot() = getSharedPreferences("arcade",0).getString("root",null)?.let(::File)
internal fun Context.managed(uri: Uri) = uri.authority == "$packageName.arcade"
internal fun Context.platformRoot(id: String): File {
    val base = requireNotNull(arcadeRoot()).canonicalFile
    val name = platforms.single { it.id == id }.id.uppercase()
    return File(base,name).also { require(it.canonicalFile == it) }
}
internal fun Context.platformTree(id: String): Uri =
    Docs.buildTreeDocumentUri("$packageName.arcade",id)

internal fun Context.prepareRoot(directory: File, replace: Boolean) {
    val root = directory.canonicalFile
    check(root.isDirectory || root.mkdirs())
    for(platform in platforms) {
        val folder = File(root,platform.id.uppercase())
        check(folder.canonicalFile == folder && (folder.isDirectory || folder.mkdir()) && folder.canWrite())
    }
    check(getSharedPreferences("arcade",0).edit().putString("root",root.path).commit())
    for(platform in platforms) {
        val prefs = shelf(platform.id)
        if(replace || prefs.getString("tree",null)==null) {
            prefs.edit().putString("tree",platformTree(platform.id).toString()).remove("last").apply()
        }
    }
}

private fun Context.physicalFolder(uri: Uri): File {
    require(uri.authority == "com.android.externalstorage.documents")
    val parts = Docs.getTreeDocumentId(uri).split(':',limit=2)
    val volume = if(parts.first()=="primary") Environment.getExternalStorageDirectory()
        else getExternalFilesDirs(null).filterNotNull().map { File(it.path.substringBefore("/Android/")) }
            .single { it.name.equals(parts.first(),true) }
    val folder = File(volume,parts[1]).canonicalFile
    require(folder.toPath().startsWith(volume.canonicalFile.toPath()) && folder.isDirectory)
    return folder
}

@Composable internal fun WithRoot(content: @Composable () -> Unit) {
    val ctx = LocalContext.current
    val scope = rememberCoroutineScope()
    val prefs = remember { ctx.getSharedPreferences("arcade",0) }
    var initial by rememberSaveable { mutableStateOf(ctx.arcadeRoot()==null && !prefs.getBoolean("individual",false)) }
    val missingAccess = remember {
        Build.VERSION.SDK_INT>=30 && ctx.arcadeRoot()!=null && !Environment.isExternalStorageManager()
    }
    var choosing by rememberSaveable { mutableStateOf(initial || missingAccess) }
    var busy by remember { mutableStateOf(false) }
    var message by remember { mutableStateOf("") }
    var version by remember { mutableIntStateOf(0) }
    val base = Environment.getExternalStorageDirectory()
    var path by rememberSaveable { mutableStateOf((ctx.arcadeRoot() ?: File(base,"EGAME")).path) }
    val previous = remember(version) { platforms.any { ctx.shelf(it.id).getString("tree",null)!=null } }
    var expanding by remember { mutableStateOf(!initial && !missingAccess && ctx.arcadeRoot()!=null &&
        platforms.any { ctx.shelf(it.id).getString("tree",null)==null }) }
    LaunchedEffect(Unit) {
        if(expanding) {
            val root=ctx.arcadeRoot()
            try {
                if(root!=null && root.isDirectory) withContext(Dispatchers.IO) { ctx.prepareRoot(root,false) }
            } catch(_:Exception) { choosing=true; message="无法创建平台目录，请检查权限或选择其他位置。" }
            finally { expanding=false }
        }
    }
    if(expanding) return
    fun finish() { initial=false; choosing=false; message=""; version++ }
    fun create() {
        if(busy) return
        busy=true
        scope.launch {
            try {
                withContext(Dispatchers.IO) { ctx.prepareRoot(File(path),!initial && ctx.arcadeRoot()?.path!=path) }
                finish()
            } catch(e: Exception) { message="无法创建平台目录，请检查权限或选择其他位置。" }
            finally { busy=false }
        }
    }
    val legacy = rememberLauncherForActivityResult(RequestPermission()) {
        if(it) create() else message="未获得存储权限，可改用分平台授权。"
    }
    val permission = rememberLauncherForActivityResult(StartActivityForResult()) {
        if(Build.VERSION.SDK_INT>=30 && Environment.isExternalStorageManager()) create()
        else message="未获得所有文件访问权限，可改用分平台授权。"
    }
    val choose = rememberLauncherForActivityResult(OpenDocumentTree()) { uri ->
        if(uri!=null) runCatching { path=ctx.physicalFolder(uri).path; message="" }
            .onFailure { message="请选择本机共享存储或 SD 卡中的目录。" }
    }
    CompositionLocalProvider(LocalRootPicker provides {
        path=(ctx.arcadeRoot() ?: File(base,"EGAME")).path
        choosing=true
    }) {
        if(!initial) key(version) { content() }
        else Box(Modifier.fillMaxSize().themeBackground().safeDrawingPadding().padding(top=48.dp),
            contentAlignment=androidx.compose.ui.Alignment.TopCenter) {
            Row(verticalAlignment=androidx.compose.ui.Alignment.CenterVertically) {
                MintIcon("pet",side=34)
                PixelText("汽水游戏厅",22,strong=true)
            }
        }
        if(choosing) ConsoleDialog({ if(!busy && !initial) choosing=false }) {
            ConsolePanel {
                val tv = (androidx.activity.compose.LocalActivity.current as? com.jdjy.rapidgba.HomeActivity)?.television == true
                if (initial && tv) com.jdjy.rapidgba.TvButton("接收串流",true) { ctx.receiveGame(true) }
                Label("游戏根目录",20,ink,true)
                Label(path,16,accent,literal=true)
                for(row in platforms.chunked(4)) Label(row.joinToString("  ·  ") { it.id.uppercase() },15,ink,true)
                Label("每个平台自动创建独立文件夹。游戏和存档留在原处，不会移动或删除。")
                if(previous) Label(if(initial || ctx.arcadeRoot()?.path==path) "保留已有目录，仅为未设置的平台创建关联。" else "应用后，所有平台将切换到新目录。",14,accent)
                if(message.isNotBlank()) Label(message,14,palette.danger)
                if(!busy) {
                    if(Build.VERSION.SDK_INT<30) {
                        MintButton("授权并使用此目录",Modifier.fillMaxWidth(),"lib",mint) {
                            legacy.launch(android.Manifest.permission.WRITE_EXTERNAL_STORAGE)
                        }
                    } else {
                        Label("统一管理本地游戏和存档需要允许访问所有文件。也可以分别授权游戏目录。",14,sub)
                        MintButton(if(Environment.isExternalStorageManager()) "使用此目录" else "授权并使用此目录",Modifier.fillMaxWidth(),"lib",mint) {
                            if(Environment.isExternalStorageManager()) create()
                            else runCatching { permission.launch(Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,Uri.parse("package:"+ctx.packageName))) }
                                .onFailure { runCatching { permission.launch(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)) }
                                    .onFailure { message="请在系统设置中允许访问所有文件。" } }
                        }
                    }
                    MenuAction("选择其他目录") { runCatching { choose.launch(null) }.onFailure { message="系统文件选择器不可用" } }
                    MenuAction(if(initial) "分平台授权目录" else "返回") {
                        if(initial) { prefs.edit().putBoolean("individual",true).apply(); finish() }
                        else choosing=false
                    }
                } else Label("正在创建目录…")
            }
        }
    }
}
