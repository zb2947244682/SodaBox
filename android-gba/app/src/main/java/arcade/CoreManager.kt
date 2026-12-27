package com.jdjy.arcade

import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.draw.alpha
import androidx.core.content.FileProvider
import androidx.lifecycle.compose.LifecycleResumeEffect
import com.jdjy.rapidgba.*
import kotlinx.coroutines.*
import org.json.JSONObject
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

private const val downloads="http://8.141.5.105/downloads/"
internal data class CoreRelease(val code:Long,val version:String,val size:Long,val hash:String)

private suspend fun fetch(name:String, limit:Long, consume:(ByteArray,Int,Long)->Unit) {
    val connection=URL(downloads+name).openConnection() as HttpURLConnection
    try {
        connection.instanceFollowRedirects=false
        connection.connectTimeout=10000
        connection.readTimeout=20000
        check(connection.responseCode==200)
        connection.inputStream.buffered().use { input ->
            val buffer=ByteArray(65536)
            var total=0L
            while(true) {
                currentCoroutineContext().ensureActive()
                val n=input.read(buffer)
                if(n<0) break
                total+=n
                require(total<=limit)
                consume(buffer,n,total)
            }
        }
    } finally { connection.disconnect() }
}

private suspend fun catalog():Map<String,CoreRelease> {
    val bytes=java.io.ByteArrayOutputStream()
    fetch("cores.json",65536) { data,n,_ -> bytes.write(data,0,n) }
    val json=JSONObject(bytes.toString("UTF-8"))
    return buildMap {
        for(p in platforms.filterIsInstance<LocalPlatform>().filter { it.id in CorePlugin.optional }) {
            val item=json.optJSONObject(p.id) ?: continue
            val release=CoreRelease(item.getLong("code"),item.getString("version"),
                item.getLong("bytes"),item.getString("sha256"))
            require(release.code>0 && release.size in 1L..268435456L &&
                release.version.matches(Regex("[0-9.]{1,24}")) && release.hash.matches(Regex("[a-f0-9]{64}")))
            put(p.id,release)
        }
        check(isNotEmpty())
    }
}

// The catalog supplies display metadata only. Trust the installed host's signing identity.
@Suppress("DEPRECATION")
private suspend fun downloadCore(ctx:Context,id:String,release:CoreRelease,progress:(Int)->Unit):File {
    if (android.os.Build.VERSION.SDK_INT < 28) error("需要 Android 9 或更高版本")
    require(id in CorePlugin.optional)
    val dir=File(ctx.cacheDir,"received-apks").apply { mkdirs() }
    val temp=File.createTempFile("plugin-", ".apk",dir)
    try {
        val digest=MessageDigest.getInstance("SHA-256")
        temp.outputStream().use { out ->
            fetch("$id.apk",release.size) { buffer,n,total ->
                out.write(buffer,0,n)
                digest.update(buffer,0,n)
                progress((100*total/release.size).toInt())
            }
        }
        check(temp.length()==release.size && digest.digest().joinToString("") { "%02x".format(it) }==release.hash)
        val pm=ctx.packageManager
        val flags=PackageManager.GET_SIGNING_CERTIFICATES
        val apk=requireNotNull(pm.getPackageArchiveInfo(temp.path,flags or PackageManager.GET_META_DATA))
        val trusted=requireNotNull(pm.getPackageInfo(ctx.packageName,flags).signingInfo).apkContentsSigners
        check(trusted.isNotEmpty() && apk.signingInfo?.apkContentsSigners?.toSet()==trusted.toSet())
        check(apk.packageName=="com.jdjy.arcade.core.$id" && apk.longVersionCode==release.code &&
            apk.versionName==release.version && apk.applicationInfo?.metaData?.getInt("com.jdjy.arcade.CORE_API")==1)
        val installed=try { pm.getPackageInfo(apk.packageName,0).longVersionCode }
            catch(_:PackageManager.NameNotFoundException) { 0L }
        check(apk.longVersionCode>installed)
        return File(dir,"core-$id-${release.code}.apk").also { check(temp.renameTo(it)) }
    } finally { temp.delete() }
}

@Composable
internal fun CoreManager(first:String?=null,close:()->Unit) {
    val ctx=LocalContext.current
    val systems=remember(first) { platforms.filterIsInstance<LocalPlatform>().sortedByDescending { it.id==first } }
    val scope=rememberCoroutineScope()
    var installed by remember { mutableStateOf(emptyMap<String,CorePlugin?>()) }
    var releases by remember { mutableStateOf(emptyMap<String,CoreRelease>()) }
    var reload by remember { mutableIntStateOf(0) }
    var status by remember { mutableStateOf("") }
    var busy by remember { mutableStateOf("") }
    var percent by remember { mutableIntStateOf(0) }
    var pending by remember { mutableStateOf<File?>(null) }
    var gba by remember { mutableStateOf(false) }
    LifecycleResumeEffect(Unit) {
        installed=systems.associate { it.id to CorePlugin.installed(ctx,it.id) }
        val versions=installed.values.filterNotNull()
        scope.launch(Dispatchers.IO) {
            for(core in versions) File(ctx.cacheDir,"received-apks/core-${core.id}-${core.code}.apk").delete()
        }
        onPauseOrDispose {}
    }
    fun install(file:File) {
        try {
            val uri=FileProvider.getUriForFile(ctx,ctx.packageName+".share",file)
            ctx.startActivity(Intent(Intent.ACTION_VIEW).setDataAndType(uri,"application/vnd.android.package-archive")
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION))
        } catch(_:Exception) { status="无法打开系统安装器" }
    }
    val permission=rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        if(android.os.Build.VERSION.SDK_INT >= 28 && ctx.packageManager.canRequestPackageInstalls()) pending?.let { install(it) }
        else status="请允许安装应用后重试"
        pending=null
    }
    LaunchedEffect(reload) {
        status="正在检查更新"
        try {
            releases=withContext(Dispatchers.IO) { catalog() }
            status=""
        } catch(e:CancellationException) { throw e }
        catch(_:Exception) { status="无法获取版本，请检查网络后重试" }
    }
    ConsoleDialog(close) {
        ConsolePanel {
            Row(verticalAlignment=Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) { Label("核心管理",20,ink,true) }
                if(busy.isEmpty()) MintButton("检查更新") { reload++ }
                else MintButton("取消下载",fill=butter,action=close)
            }
            if(status.isNotEmpty()) Label(status,14,sub)
            for(p in systems) {
                val id=p.id
                val local=installed[id]
                val remote=releases[id]
                val reason=p.unavailable()
                val update=remote!=null && remote.code>(local?.code ?: 0L)
                Row(Modifier.fillMaxWidth().plate(panel).padding(10.dp),
                    verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                    Column(Modifier.weight(1f)) {
                        Label(id.uppercase()+" · "+p.core,16,ink,true)
                        if(p==PS3) Label("实验性",13,sub)
                        val version=if(id !in CorePlugin.optional) mintText("内置") else local?.let { "v"+it.version } ?: mintText("未安装核心")
                        Label(reason ?: if(update && remote!=null) version+" → v"+remote.version+
                            " · %.1f MB".format(remote.size/1048576.0) else version,13,sub)
                    }
                    if(reason==null && update && remote!=null) {
                        val button=Modifier.width(96.dp)
                        if(busy==id) Box(button.height(48.dp).plate(butter),contentAlignment=Alignment.Center) {
                            Label("$percent%",15,deep,true)
                        }
                        else if(busy.isNotEmpty()) Box(button.height(48.dp).alpha(.55f),contentAlignment=Alignment.Center) {
                            Label(if(local==null) "安装" else "更新",15,sub)
                        }
                        else MintButton(if(local==null) "安装" else "更新",button,fill=mint) {
                            busy=id
                            percent=0
                            status=""
                            scope.launch {
                                try {
                                    val file=withContext(Dispatchers.IO) { downloadCore(ctx,id,remote) { percent=it } }
                                    if(android.os.Build.VERSION.SDK_INT >= 28 && ctx.packageManager.canRequestPackageInstalls()) install(file)
                                    else {
                                        pending=file
                                        permission.launch(Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                                            Uri.parse("package:"+ctx.packageName)))
                                    }
                                } catch(e:CancellationException) { throw e }
                                catch(_:Exception) { status="下载或校验失败，请检查网络和签名后重试" }
                                finally { busy="" }
                            }
                        }
                    } else if(local!=null && remote!=null && !update) Box(Modifier.width(96.dp).height(48.dp),contentAlignment=Alignment.Center) {
                        Label("已是最新",13,accent)
                    }
                }
            }
            MenuAction("GBA · mGBA · "+mintText("内置")) { gba=true }
            MenuAction(if(busy.isEmpty()) "返回" else "取消下载",onClick=close)
        }
    }
    if(gba) CoreChooser { gba=false }
}
