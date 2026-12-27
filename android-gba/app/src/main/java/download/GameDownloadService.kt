package com.jdjy.download

import android.app.*
import android.content.Intent
import android.os.*
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.*
import java.io.File
import java.nio.file.Files

internal fun android.content.Context.gameSources() = getSharedPreferences("downloadOrigins",0)
internal fun originKey(platform:String,tree:android.net.Uri?,name:String) = "$platform|$tree|$name"

internal data class DownloadStatus(
    val progress:String="",
    val question:Pair<String,CompletableDeferred<Boolean>>?=null,
    val result:String="",
    val success:Boolean=false,
    val cancellable:Boolean=false,
    val platform:String=""
)

internal class Downloads(val id:Int) {
    internal val state=MutableStateFlow(DownloadStatus())
    val status=state.asStateFlow()
    var cancel:()->Unit={}
    fun consume(value:DownloadStatus) { state.compareAndSet(value,DownloadStatus()) }
}

internal abstract class GameDownloadService(private val downloads:Downloads):Service() {
    private val scope=CoroutineScope(SupervisorJob()+Dispatchers.Main.immediate)
    private val manager by lazy { getSystemService(NotificationManager::class.java)!! }
    private val id=downloads.id
    private val channel="rom_downloads"
    private var active=false
    private var lastUpdate=0L
    private var platform=""
    private var canStop=true
    protected abstract val home:Class<*>
    protected abstract fun formats(platform:String):Set<String>
    protected abstract val limit:Long
    protected open suspend fun prepareDownload(src:File, name:String):File? = null
    protected abstract suspend fun save(intent:Intent,game:File):String

    final override fun onBind(intent:Intent?)=null

    private fun notification(text:String,ongoing:Boolean):Notification {
        val flags=PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        val open=Intent(this,home).setAction("gba.DOWNLOAD").putExtra("platform",platform)
            .addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP)
        val builder=(if (android.os.Build.VERSION.SDK_INT >= 26) Notification.Builder(this, channel) else Notification.Builder(this))
            .setSmallIcon(if(ongoing)android.R.drawable.stat_sys_download else android.R.drawable.stat_sys_download_done)
            .setContentTitle(com.jdjy.feedback.uiText("$platform 游戏下载")).setContentText(com.jdjy.feedback.uiText(text))
            .setContentIntent(PendingIntent.getActivity(this,id,open,flags))
            .setOnlyAlertOnce(true).setOngoing(ongoing).setAutoCancel(!ongoing)
        if(ongoing && canStop) {
            val stop=PendingIntent.getService(this,id,Intent(this,javaClass).setAction("cancel"),flags)
            builder.addAction(Notification.Action.Builder(null as android.graphics.drawable.Icon?,"取消下载",stop).build())
        }
        if(ongoing && text.endsWith("%"))builder.setProgress(100,text.substringAfterLast(' ').dropLast(1).toIntOrNull()?:0,false)
        if(ongoing && android.os.Build.VERSION.SDK_INT >= 31)builder.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE)
        return builder.build()
    }

    private fun progress(text:String) {
        downloads.state.value=DownloadStatus(progress=text,cancellable=canStop,platform=platform)
        val now=SystemClock.elapsedRealtime()
        if(now-lastUpdate>=700 || !text.contains("/s")) {
            lastUpdate=now
            manager.notify(id,notification(text,true))
        }
    }

    protected suspend fun confirmOverwrite(name:String):Boolean {
        if(getSharedPreferences("library",0).getBoolean("autoOverwrite",false))return true
        val answer=CompletableDeferred<Boolean>()
        val text="已下载，点击确认是否覆盖 $name"
        downloads.state.value=DownloadStatus(text,name to answer,platform=platform)
        manager.notify(id,notification(text,true))
        val accepted=withTimeoutOrNull(15*60000L){answer.await()}?:throw InvalidGame("等待覆盖确认超时，原游戏已保留")
        progress("正在保存并校验…")
        return accepted
    }

    final override fun onStartCommand(intent:Intent?,flags:Int,startId:Int):Int {
        if(intent?.action=="cancel") {
            if(active)downloads.cancel() else stopSelf(startId)
            return START_NOT_STICKY
        }
        if(active || intent==null)return START_NOT_STICKY
        active=true
        canStop=true
        platform=intent.getStringExtra("platform")?:"GBA"
        if (android.os.Build.VERSION.SDK_INT >= 26) manager.createNotificationChannel(NotificationChannel(channel,"游戏下载",NotificationManager.IMPORTANCE_LOW))
        manager.cancel(id+1)
        startForeground(id,notification("正在连接…",true))
        progress("正在连接…")
        val fetch=GameFetch(::progress)
        val task=scope.async(Dispatchers.IO,start=CoroutineStart.LAZY) {
            val lock=getSystemService(PowerManager::class.java)!!.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK,"Soda:GameDownload")
            val dir=Files.createTempDirectory(cacheDir.toPath(),"fetch-").toFile()
            try {
                lock.acquire(60*60_000L)
                val src=File(dir,"download.part")
                val link=intent.getStringExtra("url")
                val name=if(link!=null)fetch.fetch(android.net.Uri.encode(link, ":/?#[]@!$&'()*+,;=%"),src,limit+(8L shl 20))
                    else {
                        val uri=requireNotNull(intent.getParcelableExtra<android.net.Uri>("local"))
                        progress("正在读取 ZIP…")
                        contentResolver.openInputStream(uri)!!.use { fetch.copyLocal(it,src,limit+(8L shl 20)) }
                        "local.zip"
                    }
                val prepared=prepareDownload(src,name)
                var game=prepared ?: fetch.prepare(src,name,formats(platform),limit)
                val target=intent.getStringExtra("target")
                if(target!=null && target!=game.name && !(prepared != null && game.extension=="zip")) {
                    if(File(target).name!=target || target.startsWith(".") ||
                        !game.extension.equals(target.substringAfterLast('.'),true)) {
                        throw InvalidGame("更新的文件类型与原游戏不符")
                    }
                    val renamed=File(game.parentFile,target)
                    if(!game.renameTo(renamed))throw InvalidGame("无法保留原游戏名")
                    game=renamed
                }
                withContext(Dispatchers.Main.immediate) {
                    ensureActive()
                    canStop=false
                    progress("正在保存并校验…")
                }
                val saved=save(intent,game)
                val key=originKey(platform,intent.data,saved)
                gameSources().edit().putString(key,link).apply()
                saved
            } finally {
                if(lock.isHeld)lock.release()
                dir.deleteRecursively()
            }
        }
        downloads.cancel={
            if(canStop) {
                canStop=false
                task.cancel()
                scope.launch(Dispatchers.IO){fetch.disconnect()}
            }
        }
        scope.launch {
            val result=try {
                DownloadStatus(result="已导入 "+task.await(),success=true,platform=platform)
            } catch(e:Exception) {
                if(!isActive)return@launch
                val text=when(e) {
                    is CancellationException -> "已取消下载"
                    is InvalidGame -> e.message?:"游戏文件无效"
                    is java.util.zip.ZipException -> "ZIP 损坏或加密，无法解压"
                    is SecurityException -> "无法访问游戏目录，请重新授权"
                    else -> "导入失败，请检查文件格式、目录权限和可用空间"
                }
                DownloadStatus(result=text,platform=platform)
            }
            downloads.cancel={}
            downloads.state.value=result
            active=false
            stopForeground(STOP_FOREGROUND_REMOVE)
            manager.notify(id+1,notification(result.result,false))
            stopSelf()
        }
        return START_NOT_STICKY
    }

    override fun onTimeout(startId:Int,fgsType:Int) {
        downloads.cancel()
        stopSelf()
    }
    override fun onDestroy() {
        scope.cancel()
        downloads.cancel={}
        if(active) downloads.state.value=DownloadStatus(result="系统已中断下载，请重试",platform=platform)
        super.onDestroy()
    }
}
