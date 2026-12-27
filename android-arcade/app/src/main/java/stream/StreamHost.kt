package com.jdjy.stream

import android.app.*
import com.jdjy.rapidgba.mintText
import android.content.*
import android.os.*
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.compose.runtime.*
import androidx.core.app.NotificationCompat
import androidx.core.content.ContextCompat
import androidx.lifecycle.*
import com.journeyapps.barcodescanner.*
import kotlinx.coroutines.*
import java.util.concurrent.atomic.AtomicReference

// Activity owns the game. The foreground service only keeps a paired session alive.
internal class StreamHost(val activity:ComponentActivity, val system:String) : DefaultLifecycleObserver {
    private val service = Intent(activity,when(system) {
        "gba" -> GameStreamService::class.java
        "nds" -> DsStreamService::class.java
        else -> DiscStreamService::class.java
    })
    private val main = Handler(Looper.getMainLooper())
    private var connecting:Job? = null
    private var returned = false
    private var onEnd:()->Unit = {}
    @Volatile var link:GameLink? = null
        private set
    var active by mutableStateOf(false)
        private set
    var waiting by mutableStateOf(false)
        private set

    fun connect(code:String, started:()->Unit, ended:()->Unit) {
        if (active || waiting) return
        waiting=true
        connecting=activity.lifecycleScope.launch {
            var socket:java.net.Socket?=null
            try {
                withContext(Dispatchers.IO) { socket=connectDisplay(code,system) }
                check(activity.lifecycle.currentState.isAtLeast(Lifecycle.State.STARTED))
                lateinit var connection:GameLink
                connection=GameLink(requireNotNull(socket)) { main.post { if (link===connection) stop() } }
                check(GameStreamService.owner.compareAndSet(null,this@StreamHost))
                ContextCompat.startForegroundService(activity,service)
                returned=false
                onEnd=ended
                link=connection
                socket=null
                active=true
                connection.start()
                started()
                Toast.makeText(activity,"已串流，可息屏。返回游戏将停止串流",Toast.LENGTH_LONG).show()
            } catch (e:CancellationException) { throw e }
            catch (_:Exception) {
                GameStreamService.owner.compareAndSet(this@StreamHost,null)
                Toast.makeText(activity,"串流失败，请检查同一局域网和二维码有效期",Toast.LENGTH_LONG).show()
                if(active) stop() else ended()
            } finally {
                socket?.let { peer -> kotlin.concurrent.thread { runCatching { peer.close() } } }
                waiting=false
            }
        }
    }

    override fun onStop(owner:LifecycleOwner) { returned=active }
    override fun onStart(owner:LifecycleOwner) { if(returned) stop() }
    override fun onDestroy(owner:LifecycleOwner) = dispose()
    fun dispose() { connecting?.cancel(); stop() }
    fun stop() {
        val old=link ?: return
        link=null
        active=false
        returned=false
        old.close()
        GameStreamService.owner.compareAndSet(this,null)
        activity.stopService(service)
        onEnd()
        onEnd={}
    }
}

internal const val STREAM_CODE = "com.jdjy.stream.DISPLAY_CODE"

@Composable
internal fun rememberStreamScanner(activity: ComponentActivity, cancelled: () -> Unit = {},
                                   scanned: (String) -> Unit): () -> Unit {
    val prompt = mintText("扫描接收设备「接收串流」二维码")
    val invalid = mintText("请扫描「接收串流」页面的二维码")
    val permission = mintText("请允许访问局域网")
    val launcher = rememberLauncherForActivityResult(ScanContract()) { result ->
        val code = result.contents
        if (code != null && runCatching { parseDisplayOffer(code) }.isSuccess) scanned(code)
        else {
            if (code != null) Toast.makeText(activity, invalid, Toast.LENGTH_LONG).show()
            cancelled()
        }
    }
    fun scan() {
        launcher.launch(ScanOptions().setDesiredBarcodeFormats(ScanOptions.QR_CODE)
            .setOrientationLocked(false).setBeepEnabled(false).setPrompt(prompt))
    }
    val network=rememberLauncherForActivityResult(androidx.activity.result.contract.ActivityResultContracts.RequestPermission()) {
        if(it) scan() else {
            Toast.makeText(activity,permission,Toast.LENGTH_LONG).show()
            cancelled()
        }
    }
    return {
        if(Build.VERSION.SDK_INT>=37 && activity.checkSelfPermission(android.Manifest.permission.ACCESS_LOCAL_NETWORK)!=android.content.pm.PackageManager.PERMISSION_GRANTED)
            network.launch(android.Manifest.permission.ACCESS_LOCAL_NETWORK)
        else scan()
    }
}

@Composable
internal fun StreamHost.scanButton(started:()->Unit, ended:()->Unit={}):()->Unit {
    val scan = rememberStreamScanner(activity, ended) { connect(it, started, ended) }
    DisposableEffect(this) {
        activity.lifecycle.addObserver(this@scanButton)
        onDispose { activity.lifecycle.removeObserver(this@scanButton); dispose() }
    }
    return {
        if (active) stop()
        else if (!waiting) scan()
    }
}

internal class DsStreamService:GameStreamService()
internal class DiscStreamService:GameStreamService()
internal open class GameStreamService:Service() {
    companion object { val owner=AtomicReference<StreamHost?>() }
    private var wifi:android.net.wifi.WifiManager.WifiLock?=null
    private var wake:PowerManager.WakeLock?=null
    override fun onBind(intent:Intent?) = null
    override fun onCreate() {
        super.onCreate()
        val channel="remote_game"
        if(Build.VERSION.SDK_INT>=26) getSystemService(NotificationManager::class.java).createNotificationChannel(
            NotificationChannel(channel,"游戏串流",NotificationManager.IMPORTANCE_LOW))
        val stop=PendingIntent.getService(this,0,Intent(this,javaClass).setAction("stop"),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        val notification=NotificationCompat.Builder(this,channel)
            .setSmallIcon(com.jdjy.rapidgba.R.drawable.rapid_notification)
            .setContentTitle("汽水游戏厅 · 串流中").setContentText("本机正在运行游戏，点此断开连接")
            .setOngoing(true).setContentIntent(stop).addAction(0,"停止串流",stop).build()
        startForeground(48921,notification)
        @Suppress("DEPRECATION")
        wifi=runCatching {
            applicationContext.getSystemService(android.net.wifi.WifiManager::class.java)
                .createWifiLock(android.net.wifi.WifiManager.WIFI_MODE_FULL_HIGH_PERF,"Soda:GameStream")
                .apply { acquire() }
        }.getOrNull()
        wake=getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK,"Soda:GameStream").apply { acquire() }
    }
    override fun onStartCommand(intent:Intent?,flags:Int,startId:Int):Int {
        if (intent?.action=="stop" || owner.get()==null) { owner.get()?.stop(); stopSelf() }
        return START_NOT_STICKY
    }
    override fun onDestroy() {
        wifi?.let { if(it.isHeld) it.release() }
        wake?.let { if(it.isHeld) it.release() }
        super.onDestroy()
    }
}

@Composable
internal fun SourcePanel(host:StreamHost) {
    com.jdjy.rapidgba.ConsoleDialog({host.stop()}) {
        com.jdjy.rapidgba.ConsolePanel {
            com.jdjy.rapidgba.Label("正在串流 · "+host.system.uppercase(),20)
            com.jdjy.rapidgba.Label("可以锁屏或切到后台。返回本机游戏时会断开串流，存档保留在本机。")
            com.jdjy.rapidgba.MenuAction("停止串流") { host.stop() }
        }
    }
}
