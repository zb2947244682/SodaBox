package com.jdjy.stream

import com.jdjy.theme.*

import com.jdjy.controller.blockPadUi

import android.content.*
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.media.*
import android.os.Bundle
import android.os.Build
import android.view.*
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.compose.foundation.*
import androidx.compose.foundation.gestures.*
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.*
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.unit.*
import androidx.core.view.*
import androidx.lifecycle.lifecycleScope
import com.jdjy.arcade.*
import com.jdjy.controller.*
import com.jdjy.feedback.*
import com.jdjy.rapidgba.*
import kotlinx.coroutines.*
import kotlinx.coroutines.channels.Channel
import java.io.*
import java.net.Socket
import java.util.concurrent.ArrayBlockingQueue
import kotlin.math.roundToInt

internal fun Context.receiveGame(tv:Boolean=false) {
    startActivity(Intent(this,ScreenActivity::class.java).tvInput(this,tv).themeSnapshot(this))
}

class ScreenActivity: ComponentActivity() {
    private val tv by lazy { intent.getBooleanExtra("television",false) }
    private var status by mutableStateOf("正在准备二维码…")
    private var qr by mutableStateOf<ImageBitmap?>(null)
    private var system by mutableStateOf("")
    private var picture by mutableStateOf<Bitmap?>(null)
    private var options by mutableStateOf(false)
    private var mapping by mutableStateOf(false)
    private var filters by mutableStateOf(false)
    private var showPad by mutableStateOf(false)
    private var mode by mutableIntStateOf(0)
    private var pad:Controller?=null
    private var physical=0
    private var touchKeys=0
    private var current=Controls()
    private var job:Job?=null
    @Volatile private var server:Offer?=null
    @Volatile private var socket:Socket?=null
    private val inputs=ArrayBlockingQueue<Controls>(32)

    override fun onCreate(state:Bundle?) {
        super.onCreate(state)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON or WindowManager.LayoutParams.FLAG_SECURE)
        WindowCompat.setDecorFitsSystemWindows(window,false)
        WindowCompat.getInsetsController(window,window.decorView).apply {
            systemBarsBehavior=WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            hide(WindowInsetsCompat.Type.systemBars())
        }
        if(tv) requestedOrientation=android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
        setContent { ConsoleTheme(intent.getStringExtra("skin"),intent.getStringExtra("appearance"),
            intent.getStringExtra("language"),system) { Screen() } }
        if(Build.VERSION.SDK_INT>=37 && checkSelfPermission(android.Manifest.permission.ACCESS_LOCAL_NETWORK)!=android.content.pm.PackageManager.PERMISSION_GRANTED) {
            registerForActivityResult(androidx.activity.result.contract.ActivityResultContracts.RequestPermission()) {
                if(it) listen() else { android.widget.Toast.makeText(this,"请允许访问局域网",android.widget.Toast.LENGTH_LONG).show();finish() }
            }.launch(android.Manifest.permission.ACCESS_LOCAL_NETWORK)
        } else listen()
    }

    private fun send(next:Controls=current) {
        current=next.copy(keys=(physical or touchKeys) and 65535)
        if(!inputs.offer(current)) { inputs.clear(); inputs.offer(current) }
    }
    private fun menu() {
        pad?.clear()
        physical=0;touchKeys=0;send(Controls())
        options=true
    }
    override fun dispatchKeyEvent(event:KeyEvent):Boolean {
        if(system.isNotEmpty() && !options && pad?.key(event)==true) return true
        return blockPadUi(event) || super.dispatchKeyEvent(event)
    }
    override fun dispatchGenericMotionEvent(event:MotionEvent):Boolean {
        if(system.isNotEmpty() && !options && pad?.accepts(event)==true && event.isFromSource(InputDevice.SOURCE_JOYSTICK)) {
            pad?.motion(event)
            send(current.copy(x=event.x,y=event.y,rx=event.getAxisValue(MotionEvent.AXIS_Z),ry=event.getAxisValue(MotionEvent.AXIS_RZ)))
            return true
        }
        return blockPadUi(event) || super.dispatchGenericMotionEvent(event)
    }

    private fun listen() {
        if(job?.isActive==true) return
        status="正在准备二维码…"
        job=lifecycleScope.launch(Dispatchers.IO) {
            var message="无法连接，请确认两台设备在同一局域网"
            try {
                val (peer,id)=Offer().use { offer ->
                    server=offer
                    ensureActive()
                    qr=shareQr(offer.code)
                    offer.accept()
                }
                socket=peer
                peer.use {
                    ensureActive()
                    message="串流已结束"
                    val layout=when(id) {
                        "gba" -> PadLayout.GBA
                        "nds" -> PadLayout.NDS
                        else -> discLayout(platforms.filterIsInstance<DiscPlatform>().first { it.id==id })
                    }
                    withContext(Dispatchers.Main) {
                        inputs.clear();current=Controls();physical=0;touchKeys=0
                        mode=getSharedPreferences("viewer",0).getInt(id,0).coerceIn(DisplayFilters.names.indices)
                        pad=Controller(this@ScreenActivity,layout,Macros(getSharedPreferences("streamKeys",0),layout.gameMask).track, streaming=true).also { controller ->
                            controller.television=tv
                            controller.output={ mask -> physical=mask;send() }
                            controller.shortcut={ name,down -> if(down && name=="菜单") menu() }
                        }
                        showPad=!tv
                        qr=null
                        system=id
                        status="已连接，等待游戏画面…"
                    }
                    play(peer,id)
                }
            } catch (_:java.net.SocketTimeoutException) { message=if(socket==null) "二维码已过期" else "串流连接超时" }
            catch (_:CancellationException) { return@launch }
            catch (e:Exception) { android.util.Log.w("SodaStream",e.javaClass.simpleName) }
            finally {
                socket=null;server=null
                withContext(NonCancellable+Dispatchers.Main) {
                    pad?.clear();pad=null
                    options=false;mapping=false;filters=false;picture=null;qr=null;system="";status=message
                }
            }
        }
    }

    private suspend fun play(peer:Socket,id:String)=coroutineScope {
        val sound=Channel<ByteArray>(6,kotlinx.coroutines.channels.BufferOverflow.DROP_OLDEST)
        val frames=Channel<Pair<Int,ByteArray>>(Channel.CONFLATED)
        val decoded=java.util.concurrent.atomic.AtomicInteger()
        var sequence=0
        val writer=launch(Dispatchers.IO) {
            val out=DataOutputStream(peer.outputStream.buffered())
            var last=Controls()
            fun axis(f:Float) = out.writeShort((f.coerceIn(-1f,1f)*32767).roundToInt())
            try {
                while(isActive) {
                    last=inputs.poll(120,java.util.concurrent.TimeUnit.MILLISECONDS) ?: last
                    out.writeShort(last.keys);out.writeInt(last.touch)
                    axis(last.x);axis(last.y);axis(last.rx);axis(last.ry);out.writeInt(decoded.get());out.flush()
                }
            } finally { runCatching { peer.close() } }
        }
        val audio=launch(Dispatchers.IO) {
            val stereo=AudioFormat.CHANNEL_OUT_STEREO
            val pcm=AudioFormat.ENCODING_PCM_16BIT
            val track=runCatching { AudioTrack(AudioManager.STREAM_MUSIC,48000,stereo,pcm,
                maxOf(8192,AudioTrack.getMinBufferSize(48000,stereo,pcm)),AudioTrack.MODE_STREAM) }.getOrNull() ?: return@launch
            try {
                track.play()
                for (bytes in sound) track.write(bytes,0,bytes.size)
            } catch (_:IllegalStateException) {} finally { track.release() }
        }
        val decoder=launch(Dispatchers.Default) {
            val filter=FrameFilter(if(id=="nds")2 else 1)
            for ((number,bytes) in frames) {
                val info=BitmapFactory.Options().apply { inJustDecodeBounds=true }
                BitmapFactory.decodeByteArray(bytes,0,bytes.size,info)
                require(info.outWidth in 1..1280 && info.outHeight in 1..960 && info.outMimeType=="image/jpeg")
                if(id=="nds") require(info.outWidth==256 && info.outHeight==384)
                val bitmap=BitmapFactory.decodeByteArray(bytes,0,bytes.size) ?: continue
                picture=filter.render(bitmap,mode)
                decoded.set(number)
                // Wake the input writer without putting an outdated control state back in the queue.
                withContext(Dispatchers.Main) { if (inputs.isEmpty()) inputs.offer(current) }
            }
        }
        val input=DataInputStream(peer.inputStream.buffered())
        try {
            while(isActive) {
                val type=input.readUnsignedByte()
                if(type==0) continue
                val n=input.readInt()
                require(type==FRAME && n in 1..MAX_JPEG || type==SOUND && n in 4..32768 && n%4==0)
                val data=ByteArray(n)
                input.readFully(data)
                if(type==FRAME) frames.trySend(++sequence to data) else sound.trySend(data)
            }
        } finally { writer.cancel();decoder.cancel();audio.cancel();peer.close() }
    }

    override fun onStop() {
        super.onStop()
        if (!isChangingConfigurations) {
            job?.cancel()
            kotlin.concurrent.thread { server?.close();runCatching { socket?.close() } }
            finish()
        }
    }

    @Composable private fun Screen() {
        BackHandler {
            when {
                mapping -> mapping=false
                filters -> filters=false
                options -> options=false
                system.isNotEmpty() -> menu()
                else -> finish()
            }
        }
        BoxWithConstraints(Modifier.fillMaxSize().then(if(system.isEmpty()) Modifier.themeBackground() else Modifier.background(Color.Black).themeShell(palette)),
            contentAlignment=Alignment.Center) {
            val code=qr
            val id=system
            val disc=platforms.filterIsInstance<DiscPlatform>().find { it.id==id }
            if(code!=null) {
                val size=minOf(maxWidth,maxHeight)*.72f
                val help:@Composable ()->Unit={
                    Column(Modifier.widthIn(max=360.dp).padding(16.dp),verticalArrangement=Arrangement.spacedBy(12.dp)) {
                        Label("接收串流",23,ink,true)
                        Label("两台设备连接同一局域网。在另一台手机或平板上打开「我的」→「扫码串流」，扫描此码后选择游戏。")
                        Label("二维码两分钟内有效，仅供自己的设备扫描。",14,sub)
                        if (tv) Label("游戏请使用手柄，遥控器仅操作菜单",14,sub)
                        TvButton("返回",true) { finish() }
                    }
                }
                if(maxWidth>maxHeight) Row(Modifier.safeDrawingPadding(),verticalAlignment=Alignment.CenterVertically) {
                    Image(code,"串流二维码",Modifier.size(size))
                    Box(Modifier.verticalScroll(rememberScrollState())) { help() }
                } else Column(Modifier.safeDrawingPadding().verticalScroll(rememberScrollState()),horizontalAlignment=Alignment.CenterHorizontally) {
                    Image(code,"串流二维码",Modifier.size(size));help()
                }
            } else if(picture==null) Column(Modifier.widthIn(max=380.dp).padding(24.dp),verticalArrangement=Arrangement.spacedBy(12.dp)) {
                Label(status,18,if(id.isEmpty()) ink else Color.White,true)
                if(id.isEmpty() && !status.startsWith("正在")) TvButton("重新连接",true) { listen() }
                TvButton("返回") { finish() }
            }
            if(id.isNotEmpty()) {
                pad?.let { controller ->
                    WatchPads(controller) { send(Controls()) }
                }
                val nds=id=="nds"
                val side=nds && maxWidth>maxHeight
                val aspect=disc?.aspect ?: if(!nds)1.5f else if(side)8f/3 else 2f/3
                val width=minOf(maxWidth,maxHeight*aspect)
                val height=width/aspect
                val align=if(showPad && maxHeight>maxWidth) Alignment.TopCenter else Alignment.Center
                picture?.let { bitmap ->
                    val displaySize = with(androidx.compose.ui.platform.LocalDensity.current) {
                        IntSize(width.roundToPx(),height.roundToPx())
                    }
                    val area = IntSize(constraints.maxWidth,constraints.maxHeight)
                    val display = IntRect(align.align(displaySize,area,androidx.compose.ui.unit.LayoutDirection.Ltr),displaySize).toRect()
                    val pivot = if (showPad && maxHeight > maxWidth)
                        display.bottom + (area.height-display.bottom)*.16f else null
                    if (nds) {
                        val top = if (side) display.copy(right=display.center.x) else display.copy(bottom=display.center.y)
                        val touch = if (side) display.copy(left=display.center.x) else display.copy(top=display.center.y)
                        HandheldCase(palette,top,pivot,touch,joined=true)
                    } else HandheldCase(palette,display,pivot,badge=if (id=="gba") "SODA   ADVANCE" else "SODA   "+id.uppercase())
                    Canvas(Modifier.size(width,height).align(align).themeFrame(palette,!palette.pixel).pointerInput(nds,side) {
                        if(nds) awaitEachGesture {
                            fun move(p:Offset) {
                                val x=if(side) p.x*2/size.width-1 else p.x/size.width
                                val y=if(side) p.y/size.height else p.y*2/size.height-1
                                send(current.copy(touch=if(x>=0 && y>=0) (x*256).toInt().coerceIn(0,255)+256*(y*192).toInt().coerceIn(0,191) else -1))
                            }
                            val down=awaitFirstDown()
                            try { move(down.position);drag(down.id) { move(it.position);it.consume() } }
                            finally { send(current.copy(touch=-1)) }
                        }
                    }) {
                        val pieces=if(side) 2 else 1
                        val w=size.width.toInt()/pieces
                        val h=bitmap.height/pieces
                        repeat(pieces) { i ->
                            drawImage(bitmap.asImageBitmap(),IntOffset(0,i*h),IntSize(bitmap.width,h),IntOffset(i*w,0),
                                IntSize(w,size.height.toInt()),filterQuality=if(DisplayFilters.smooth(mode)) FilterQuality.Low else FilterQuality.None)
                        }
                    }
                }
                if(showPad && !options) pad?.let { control ->
                    val names=if(disc!=null) control.game else listOf("B","A","Y","X","上","下","左","右","L","R","Select","Start")
                        .map { if(it in control.game)it else "" }
                    DiscControls(disc ?: SFC,names,{ i,down ->
                        val bit=control.game.indexOf(names[i])
                        if(bit>=0) {
                            touchKeys=if(down)touchKeys or (1 shl bit) else touchKeys and (1 shl bit).inv()
                            send()
                        }
                    }) { source,x,y ->
                        send(if(source==com.swordfish.libretrodroid.GLRetroView.MOTION_SOURCE_ANALOG_LEFT) current.copy(x=x,y=y)
                            else current.copy(rx=x,ry=y))
                    }
                }
                if(!tv && !options) MintButton("串流",Modifier.align(Alignment.TopEnd).safeDrawingPadding().padding(6.dp),fill=panel.copy(alpha=.75f)) { menu() }
                if(mapping) pad?.let { controller ->
                    MappingDialog(controller, close = { mapping=false })
                } else if(filters) FilterPicker(mode,{filters=false}) {
                    mode=it
                    getSharedPreferences("viewer",0).edit().putInt(id,it).apply()
                } else if(options) ConsoleDialog({options=false}) {
                    ConsolePanel {
                        TvButton("继续游戏",true) { options=false }
                        TvButton("手柄映射") { mapping=true }
                        TvButton("滤镜 · "+DisplayFilters.names[mode]) { filters=true }
                        if (!tv) TvButton(if(showPad)"隐藏触控按键" else "显示触控按键") { showPad=!showPad;options=false }
                        TvButton("停止串流") { finish() }
                    }
                }
            }
        }
    }
}
