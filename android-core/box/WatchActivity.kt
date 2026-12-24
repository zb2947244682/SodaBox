package com.jdjy.litebox

import android.os.Bundle
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import kotlinx.coroutines.*
import android.view.WindowManager
import android.view.MotionEvent
import androidx.activity.ComponentActivity
import androidx.activity.compose.*
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.unit.*
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import com.jdjy.flashcast.ui.theme.FlashCastTheme
import org.webrtc.SurfaceViewRenderer
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions

// The QR code carries no endpoint. Only the phone's configured service may receive a request.
private val remotePattern = Regex("soda-remote://(?:v1/([a-f0-9]{32})|v1p/([a-f0-9]{64}))")
internal fun remoteTicket(raw: String): String? =
    remotePattern.matchEntire(raw)?.let { it.groupValues[1] + it.groupValues[2] }

class WatchActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        setContent { FlashCastTheme { Watch() } }
    }
    @Composable private fun Input(value: String, password: Boolean = false, change: (String) -> Unit) {
        BasicTextField(value,change,Modifier.fillMaxWidth().background(panel).padding(14.dp),
            visualTransformation=if(password) PasswordVisualTransformation() else VisualTransformation.None,
            keyboardOptions=if(password) KeyboardOptions(keyboardType=KeyboardType.Password) else KeyboardOptions.Default,
            textStyle=TextStyle(color=ink,fontSize=16.sp),cursorBrush=SolidColor(accent),singleLine=true)
    }
    @Composable private fun Watch() {
        val prefs=remember { getSharedPreferences("meeting",0) }
        var address by remember { mutableStateOf(prefs.getString("url",MEETING_URL)!!) }
        val scope = rememberCoroutineScope()
        var password by remember { mutableStateOf("") }
        val passwords = remember { RemotePasswords(this@WatchActivity) }
        var code by remember { mutableStateOf("") }
        val normalized = code.replace(Regex("[-\\s]"), "").lowercase()
        val device = normalized.takeIf { it.matches(Regex("[a-f0-9]{64}")) }?.take(32)
        val protectedTicket = device != null
        var remembered by remember(device) { mutableStateOf(false) }
        LaunchedEffect(device) {
            if (device != null) {
                val saved = withContext(Dispatchers.IO) { passwords.read(device) }
                remembered = saved != null
                if (password.isEmpty() && saved != null) password = saved
            }
        }
        var status by remember { mutableStateOf("输入电脑生成的一次性连接码") }
        var stats by remember { mutableStateOf("") }
        var relay by remember { mutableStateOf(false) }
        var fullscreen by remember { mutableStateOf(false) }
        var allowed by remember { mutableStateOf(false) }
        var draft by remember { mutableStateOf("") }
        var muted by remember { mutableStateOf(true) }
        var height by remember { mutableIntStateOf(720) }
        var fps by remember { mutableIntStateOf(30) }
        var surface by remember { mutableStateOf<SurfaceViewRenderer?>(null) }
        var peer by remember { mutableStateOf<MeetingPeer?>(null) }
        fun disconnect() {
            peer?.close()
            peer=null
            surface=null
            muted=true
            stats=""
            allowed=false
            draft=""
            fullscreen=false
        }
        fun start() {
            if (!protectedTicket && !normalized.matches(Regex("[a-f0-9]{32}"))) {
                status="请输入完整的连接码"
                return
            }
            try {
                if ((protectedTicket || password.isNotEmpty()) && password.trim().length < 8) {
                    status = "请输入电脑设置的访问密码（至少 8 位）"
                    return
                }
                MeetingPeer.endpoint(address)
                val screen=SurfaceViewRenderer(this@WatchActivity)
                surface=screen
                val pass = password
                val session=MeetingPeer(this@WatchActivity,screen,{status=it},{stats=it},{allowed=it;draft=""},{disconnect()}) {
                    if (device != null) scope.launch {
                        val saved = withContext(Dispatchers.IO) { passwords.save(device, pass) }
                        if (!saved) status = "已连接，但无法保存访问密码"
                    }
                }
                screen.setOnTouchListener { v,e ->
                    when(e.actionMasked){
                        MotionEvent.ACTION_DOWN -> session.point(1,e.x,e.y,v.width,v.height)
                        MotionEvent.ACTION_UP,MotionEvent.ACTION_CANCEL -> session.point(2,e.x,e.y,v.width,v.height)
                        MotionEvent.ACTION_MOVE -> session.point(0,e.x,e.y,v.width,v.height)
                        else -> false
                    }
                }
                peer=session
                session.setQuality(height,fps)
                val ticket = code
                password = ""
                status = "正在连接…"
                scope.launch {
                    try {
                        val pairing = withContext(Dispatchers.Default) { pairingId(ticket, pass) }
                        if (peer === session) session.start(address, pairing, relay)
                    } catch (e: CancellationException) { throw e }
                    catch (_: Exception) {
                        if (peer === session) {
                            disconnect()
                            status = "无法建立连接，请检查连接码、密码和服务地址"
                        }
                    }
                }
                prefs.edit().putString("url",address).apply()
                code=""
            } catch (_: Exception) {
                disconnect()
                status="无法启动，请检查地址和设备兼容性"
            }
        }
        val permission=rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) {
            if(it)start() else status="请允许本地网络访问"
        }
        fun request() {
            if (peer != null) return
            if (android.os.Build.VERSION.SDK_INT >= 37)
                permission.launch(android.Manifest.permission.ACCESS_LOCAL_NETWORK)
            else start()
        }
        val scanner = rememberLauncherForActivityResult(ScanContract()) { result ->
            val raw = result.contents
            val ticket = raw?.let(::remoteTicket)
            when {
                raw == null -> status = "扫码已取消，可重新扫码或输入连接码"
                ticket == null -> status = "请扫描电脑上「远程协助」生成的二维码"
                else -> {
                    code = ticket
                    password = ""
                    if (ticket.length == 64) status = "已扫码，请输入被控电脑设置的访问密码"
                    else request()
                }
            }
        }
        fun scan() {
            scanner.launch(ScanOptions().setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                .setBeepEnabled(false).setPrompt("扫描电脑端「远程协助」一次性连接码"))
        }
        LaunchedEffect(Unit) {
            if (intent.getBooleanExtra("scanRemote", false)) {
                intent.removeExtra("scanRemote")
                scan()
            }
        }
        BackHandler { if(fullscreen)fullscreen=false else finish() }
        DisposableEffect(Unit) { onDispose { peer?.close() } }
        LaunchedEffect(fullscreen) {
            val controls=WindowCompat.getInsetsController(window,window.decorView)
            if(fullscreen)controls.hide(WindowInsetsCompat.Type.systemBars())
            else controls.show(WindowInsetsCompat.Type.systemBars())
        }
        Box(Modifier.fillMaxSize().background(Color.Black)) {
            Column(if(fullscreen) Modifier.fillMaxSize() else Modifier.fillMaxSize().background(Color(0xff0d1421)).safeDrawingPadding()) {
                if(!fullscreen) {
                    Row(Modifier.padding(horizontal=16.dp,vertical=10.dp),verticalAlignment=Alignment.CenterVertically) {
                        Label("‹ 返回",16,accent,true,Modifier.clickable {finish()}.padding(8.dp))
                        Label("远程协助",19,ink,true,Modifier.padding(start=12.dp))
                    }
                    Label(status,15,sub,false,Modifier.padding(horizontal=18.dp,vertical=4.dp))
                }
                surface?.let { view ->
                    AndroidView(factory={ view },modifier=if(fullscreen)Modifier.fillMaxSize()
                        else Modifier.fillMaxWidth().weight(1f).background(Color.Black))
                }
                if(!fullscreen) {
                    Column(Modifier.fillMaxWidth().then(if(peer!=null)Modifier.heightIn(max=300.dp) else Modifier.weight(1f))
                        .verticalScroll(rememberScrollState()).padding(16.dp),verticalArrangement=Arrangement.spacedBy(12.dp)) {
                        if(peer==null) {
                            Action("扫码连接电脑",true) { scan() }
                            Input(code){
                                if (device != null && !it.replace("-", "").startsWith(device, true)) password = ""
                                code=it.take(88)
                            }
                            Label(if(protectedTicket)"访问密码（必填）" else "访问密码（对方设置时填写）",15,sub)
                            Input(password, true){password=it.take(128)}
                            if (device != null && remembered) Action("忘记该电脑的密码") {
                                passwords.forget(device)
                                password = ""
                                remembered = false
                            }
                            Action("请求连接") { request() }
                            Action(if(relay)"连接方式 · 强制中继" else "连接方式 · 优先直连"){relay=!relay}
                            Label("登记与中继服务地址",15,sub)
                            Input(address){address=it.trim().take(256)}
                            Action("恢复默认地址"){address=MEETING_URL;prefs.edit().remove("url").apply()}
                        } else {
                            if(stats.isNotEmpty())Label(stats+if(allowed)" · 已授权键鼠" else " · 仅查看",14,accent)
                            if (!allowed) Label("当前仅查看。请在电脑共享整个显示器，点「授权单个窗口」，切到目标窗口并按 Ctrl + Alt + F11。",14,sub)
                            if(allowed){
                                Label("点按或拖动屏幕，输入文字后点击发送",14,sub)
                                Input(draft){draft=it.take(128)}
                                Row(horizontalArrangement=Arrangement.spacedBy(8.dp)){
                                    Action("发送"){draft.forEach{peer?.gesture(8,it.code)};draft=""}
                                    Action("退格"){peer?.gesture(7,8)}
                                    Action("回车"){peer?.gesture(7,13)}
                                }
                            }
                            Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                                Action("全屏"){fullscreen=true}
                                Action(if(muted)"开启声音" else "静音"){muted=!muted;peer?.mute(muted)}
                                Action("断开"){disconnect();status="已断开连接"}
                            }
                        }
                        Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                            for(n in listOf(540,720,1080)) Action("${n}p",height==n){height=n;peer?.setQuality(height,fps)}
                        }
                        Label("目标帧率",14,sub)
                        Row(horizontalArrangement=Arrangement.spacedBy(6.dp)) {
                            for(n in listOf(15,30,45,60)) Action("$n",fps==n){fps=n;peer?.setQuality(height,fps)}
                        }
                    }
                }
            }
            if(fullscreen)Label("退出全屏",14,ink,true,Modifier.align(Alignment.TopEnd).safeDrawingPadding()
                .padding(10.dp).background(panel).clickable{fullscreen=false}.padding(12.dp))
        }
    }
}
