package com.jdjy.arcade

import com.jdjy.theme.*

import com.jdjy.controller.blockPadUi

import com.jdjy.stream.*

import android.os.Bundle
import android.view.*
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.*
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.unit.*
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.*
import com.jdjy.controller.*
import com.jdjy.controller.Controller
import com.jdjy.feedback.*
import com.jdjy.rapidgba.*
import com.jdjy.overlay.*
import com.swordfish.libretrodroid.*
import kotlinx.coroutines.*
import java.io.File
import java.util.zip.ZipInputStream

// Each disc session owns one native core and GL context in the private :disc process.
class DiscPlayer : ComponentActivity() {
    private lateinit var system:DiscPlatform
    private lateinit var view:GLRetroView
    private lateinit var pad:Controller
    private lateinit var macros:Macros
    private lateinit var saveDir:File
    private lateinit var game:String
    private var sheet by mutableStateOf("")
    private var status by mutableStateOf("正在准备游戏…")
    private var ready by mutableStateOf(false)
    private val television by lazy { intent.getBooleanExtra("television", false) }
    private var showKeys by mutableStateOf(true)
    private val streaming by lazy { !television && intent.getBooleanExtra("stream",false) }
    private val cast by lazy { StreamHost(this,system.id) }
    private var offscreen:DiscOutput?=null
    private var filter by mutableIntStateOf(0)
    private var selecting by mutableStateOf(false)
    private var slot by mutableIntStateOf(1)
    private var hardware=0
    private var touch=0
    private var sent=0
    private var tick=0
    private val session=object:LifecycleOwner {
        override val lifecycle=LifecycleRegistry(this)
    }

    override fun onCreate(savedInstanceState:Bundle?) {
        super.onCreate(savedInstanceState)
        system=platforms.filterIsInstance<DiscPlatform>().single { it.id==intent.getStringExtra("system") }
        game=requireNotNull(intent.getStringExtra("name"))
        require(system.accepts(game))
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        androidx.core.view.WindowCompat.setDecorFitsSystemWindows(window,false)
        androidx.core.view.WindowCompat.getInsetsController(window,window.decorView).apply {
            systemBarsBehavior=androidx.core.view.WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            hide(androidx.core.view.WindowInsetsCompat.Type.systemBars())
        }
        if (television) {
            requestedOrientation = android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
            showKeys = false
        }
        val layout=discLayout(system)
        macros=Macros(getSharedPreferences("macros."+system.id,0),layout.gameMask).apply { load(game) }
        pad=Controller(this,layout,macros.track).also {
            it.television = television
            it.output={ mask -> hardware=mask }
            it.shortcut={ action,down ->
                if(action=="倍速" && ready) view.frameSpeed=if(down) 2 else 1
                else if(down) command(action)
            }
        }
        filter=getSharedPreferences("disc-filters",0).getInt(system.id,0).coerceIn(DisplayFilters.names.indices)
        setContent { ConsoleTheme(intent.getStringExtra("skin"),intent.getStringExtra("appearance"),
            intent.getStringExtra("language"),system.id) {
            if (streaming) {
                val scan=cast.scanButton({ startGame() },{ finish() })
                LaunchedEffect(Unit) {
                    val code = intent.getStringExtra(com.jdjy.stream.STREAM_CODE)
                    intent.removeExtra(com.jdjy.stream.STREAM_CODE)
                    if (code == null) scan() else cast.connect(code, { startGame() }, { finish() })
                }
                if(sheet=="error") ConsoleDialog({ finish() }) { ConsolePanel { Label(status); MenuAction("返回游戏库") { finish() } } }
                else if (cast.active) SourcePanel(cast)
                else Box(Modifier.fillMaxSize().background(palette.canvas),contentAlignment=Alignment.Center) { Label("正在连接…") }
            } else Player()
        } }
        if(!streaming) startGame()
    }

    private fun startGame() {
        lifecycleScope.launch {
            try {
                val data=withContext(Dispatchers.IO) { prepare() }
                val surface=GLRetroView(this@DiscPlayer,data)
                view=surface
                launch { surface.getGLRetroErrors().collect { fail("核心启动失败 ($it)，请检查镜像或设备的图形支持。") } }
                launch { surface.getGLRetroEvents().collect {
                    if(it==GLRetroView.GLRetroEvents.FrameRendered) {
                        if(!ready && sheet!="error") { ready=true; status="" }
                        if(sheet.isEmpty() && session.lifecycle.currentState==Lifecycle.State.RESUMED) frame()
                    }
                } }
                session.lifecycle.addObserver(surface)
                updateLifecycle()
                status="正在启动 "+system.core
                if(streaming) {
                    offscreen=DiscOutput(this@DiscPlayer,system.aspect,cast)
                    offscreen?.show(surface)
                } else hasView=true
                delay(if(system==PS3) 300000 else 30000)
                if(!ready && sheet.isEmpty()) fail("未收到游戏画面，请检查镜像和核心兼容性。")
            } catch(e:CancellationException) { throw e }
            catch(e:ImportFailure) { fail(e.reason) }
            catch(_:Exception) { fail("无法打开游戏，请检查文件、目录权限和可用空间。") }
            catch(_:UnsatisfiedLinkError) { fail("此设备无法加载模拟器核心。") }
        }
    }

    private external fun preparePlay(path:String):Boolean

    private suspend fun prepare():GLRetroViewData {
        val plugin=requireNotNull(CorePlugin.installed(this,system.id))
        val core=plugin.library(this,system.library)
        if(system==PS2) {
            System.loadLibrary("play_vm")
            check(preparePlay(core))
        }
        val root=intent.getStringExtra("directory")?.let(::File)
        val home=root ?: File(filesDir,system.id)
        saveDir=File(home,"Saves")
        val sys=if(system==PS3 || system==PSX) home else File(filesDir,"system/"+system.id)
        for(f in listOf(saveDir,sys)) check((f.isDirectory || f.mkdirs()) && f.canWrite())
        if(system==PS2) {
            // Play! Android uses this variable instead of the libretro save path
            // in retro_init. Only the private :disc process sees this override.
            android.system.Os.setenv("EXTERNAL_STORAGE",saveDir.absolutePath,true)
        }
        if(system==PSP) plugin.installPspResources(sys)
        if(system==PS3) {
            if(!File(sys,"PS3UPDAT.PUP").isFile && !File(sys,"rpcs3/PS3UPDAT.PUP").isFile &&
                !File(sys,"rpcs3/dev_flash/sys").isDirectory) throw ImportFailure("请先在 PS3 目录放入 PS3UPDAT.PUP")
        }
        if(root==null && game.endsWith(".cue",true)) throw ImportFailure("多文件镜像请使用统一游戏根目录")
        val file=if(root!=null) File(root,game).also {
            require(it.canonicalFile.parentFile==root.canonicalFile && it.isFile && it.canRead())
        } else {
            // Third-party SAF providers may not expose a seekable native path.
            val cache=File(cacheDir,"disc").apply { mkdirs() }
            cache.listFiles()?.forEach { it.delete() }
            val size=intent.getLongExtra("size",0)
            require(size<=0 || cache.usableSpace>size)
            File(cache,game).also { copyImage(this,requireNotNull(intent.data),size,it.outputStream()) }
        }
        require(file.length()>0)
        if((system==PSP || system==PS2) && game.endsWith(".elf",true)) {
            // Reject truncated or non-MIPS executables before entering the native loader.
            java.io.RandomAccessFile(file,"r").use { input ->
                check(input.length()>=84 && input.readInt()==0x7f454c46 && input.readUnsignedShort()==0x0101)
                input.seek(18)
                require(input.readUnsignedShort()==0x0800)
                input.seek(28)
                val offset=Integer.reverseBytes(input.readInt()).toLong()
                require(offset>=52 && offset+32<=input.length())
                input.seek(offset+4)
                val start=Integer.reverseBytes(input.readInt()).toLong()
                input.skipBytes(4)
                val module=Integer.reverseBytes(input.readInt()) and Int.MAX_VALUE
                val length=Integer.reverseBytes(input.readInt()).toLong()
                require(start>=0 && length>=0 && start+length<=input.length())
                if(system==PSP) require(module.toLong()+52<=input.length())
            }
        }
        return GLRetroViewData(this).apply {
            coreFilePath=if(streaming) {
                check(DiscAudio.open(core))
                "libstreamcore.so"
            } else core
            if(system.saveRam) {
                val ram=File(saveDir,"$game.srm")
                if(ram.length() in 1..(8L shl 20)) saveRAMState=ram.readBytes()
            }
            gameFilePath=file.path
            systemDirectory=sys.path
            savesDirectory=saveDir.path
            rumbleEventsEnabled=false
        }
    }

    private var hasView by mutableStateOf(false)
    private fun fail(text:String) { status=text; sheet="error" }
    private fun updateLifecycle() {
        if(!::view.isInitialized || isDestroyed) return
        session.lifecycle.currentState=if(cast.active || lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED))
            Lifecycle.State.RESUMED else Lifecycle.State.STARTED
    }
    override fun onPostResume() { super.onPostResume(); updateLifecycle() }
    private fun checkpoint() {
        if(!ready || !system.saveRam) return
        view.queueEvent {
            runCatching {
                val bytes=view.serializeSRAM(false)
                if(bytes.isNotEmpty()) {
                    val file=android.util.AtomicFile(File(saveDir,"$game.srm"))
                    val out=file.startWrite()
                    try { out.write(bytes); file.finishWrite(out) }
                    catch(e:Exception) { file.failWrite(out); throw e }
                }
            }.onFailure { android.util.Log.w("Arcade","Save RAM",it) }
        }
    }
    override fun onPause() {
        if (cast.active && !isFinishing) { super.onPause(); return }
        checkpoint()
        release()
        if(::view.isInitialized) {
            // GLSurfaceView waits synchronously for retro_run. A halted guest can
            // stop submitting frames, so bound shutdown in this private process.
            val guard=kotlin.concurrent.thread(isDaemon=true,name="Disc shutdown") {
                try { Thread.sleep(3200); android.os.Process.killProcess(android.os.Process.myPid()) }
                catch(_:InterruptedException) {}
            }
            try { session.lifecycle.currentState=Lifecycle.State.STARTED }
            finally { guard.interrupt() }
        }
        super.onPause()
    }
    override fun onDestroy() {
        if(streaming) { checkpoint();cast.dispose() }
        if(::view.isInitialized) session.lifecycle.currentState=Lifecycle.State.DESTROYED
        offscreen?.close()
        super.onDestroy()
        if(isFinishing) {
            File(cacheDir,"disc").listFiles()?.forEach { it.delete() }
            android.os.Process.killProcess(android.os.Process.myPid())
        }
    }
    private fun release() {
        touch=0
        pad.clear()
        if(ready && session.lifecycle.currentState==Lifecycle.State.RESUMED) {
            send(0)
            view.sendMotionEvent(GLRetroView.MOTION_SOURCE_ANALOG_LEFT,0f,0f)
            view.sendMotionEvent(GLRetroView.MOTION_SOURCE_ANALOG_RIGHT,0f,0f)
        }
    }
    private fun menu(next:String) {
        release()
        if(next=="menu") checkpoint()
        sheet=next
        view.audioEnabled=next.isEmpty()
        view.renderMode=if(next.isEmpty()) android.opengl.GLSurfaceView.RENDERMODE_CONTINUOUSLY
            else android.opengl.GLSurfaceView.RENDERMODE_WHEN_DIRTY
    }
    private var stateBusy by mutableStateOf(false)
    private suspend fun <T> onCore(block:()->T):T = withTimeout(10000) {
        val result=CompletableDeferred<T>(coroutineContext.job)
        view.queueEvent {
            if(result.isActive) runCatching(block).fold({ result.complete(it) },{ result.completeExceptionally(it) })
        }
        result.await()
    }
    private fun command(action:String) {
        if(!ready || stateBusy) return
        when(action) {
            "菜单" -> menu("menu")
            "切换槽位" -> { slot=slot%9+1; hint("槽位 $slot") }
            "快存","快读" -> {
                if(system==PS3) return
                stateBusy=true
                val selected=slot
                val file=android.util.AtomicFile(File(saveDir,"$game.$selected.state"))
                lifecycleScope.launch {
                    try {
                        if(action=="快存") {
                            val bytes=onCore { view.serializeState(false) }
                            check(bytes.isNotEmpty())
                            withContext(Dispatchers.IO) {
                                val out=file.startWrite()
                                try { out.write(bytes); file.finishWrite(out) }
                                catch(e:Exception) { file.failWrite(out); throw e }
                            }
                        } else {
                            val bytes=withContext(Dispatchers.IO) {
                                file.openRead().use { input ->
                                    val length=input.channel.size()
                                    require(length in 1..(128L shl 20))
                                    ByteArray(length.toInt()).also { java.io.DataInputStream(input).readFully(it) }
                                }
                            }
                            check(onCore { view.unserializeState(bytes,false) })
                        }
                        hint("$action · $selected")
                        if(sheet=="menu") menu("")
                    } catch(_:Exception) { hint("操作失败，请检查槽位和核心支持") }
                    finally { stateBusy=false }
                }
            }
        }
    }
    private fun hint(text:String) = Toast.makeText(this,text,Toast.LENGTH_SHORT).show()
    private fun frame() {
        cast.link?.let { peer ->
            val input=peer.controls
            send(peer.buttons() and pad.layout.gameMask)
            if(system.sticks>0) view.sendMotionEvent(GLRetroView.MOTION_SOURCE_ANALOG_LEFT,input.x,input.y)
            if(system.sticks>1) view.sendMotionEvent(GLRetroView.MOTION_SOURCE_ANALOG_RIGHT,input.rx,input.ry)
            return
        }
        var bits=(touch or hardware or pad.sequences.sample()) and pad.layout.gameMask
        if(++tick%6<3) bits=bits or ((hardware ushr 16) and 3)
        send(macros.track.sample(bits))
    }
    private fun send(bits:Int) {
        val delta=sent xor bits
        if(delta==0) return
        for(i in pad.game.indices) if(delta and (1 shl i)!=0)
            view.sendKeyEvent(if(bits and (1 shl i)!=0) KeyEvent.ACTION_DOWN else KeyEvent.ACTION_UP,discCodes[system.positions[i]])
        sent=bits
    }
    override fun dispatchKeyEvent(event:KeyEvent):Boolean {
        if(!streaming && ready && sheet.isEmpty() && pad.key(event)) return true
        return blockPadUi(event) || super.dispatchKeyEvent(event)
    }
    override fun dispatchGenericMotionEvent(event:MotionEvent):Boolean {
        if(!streaming && ready && sheet.isEmpty() && pad.accepts(event) && event.isFromSource(InputDevice.SOURCE_JOYSTICK)) {
            pad.motion(event)
            view.sendMotionEvent(GLRetroView.MOTION_SOURCE_ANALOG_LEFT,event.x,event.y)
            if(system.sticks>1) view.sendMotionEvent(GLRetroView.MOTION_SOURCE_ANALOG_RIGHT,event.getAxisValue(MotionEvent.AXIS_Z),event.getAxisValue(MotionEvent.AXIS_RZ))
            return true
        }
        return blockPadUi(event) || super.dispatchGenericMotionEvent(event)
    }

    @Composable private fun Player() {
        WatchPads(pad) {
            if (ready && !streaming && system.sticks>0) {
                view.sendMotionEvent(GLRetroView.MOTION_SOURCE_ANALOG_LEFT,0f,0f)
                if(system.sticks>1) view.sendMotionEvent(GLRetroView.MOTION_SOURCE_ANALOG_RIGHT,0f,0f)
            }
        }
        BackHandler { if(!ready) finish() else menu("menu") }
        BoxWithConstraints(Modifier.fillMaxSize().background(Color.Black).themeShell(palette)) {
            val placement = rememberScreenPlacement(if (television) system.id + ".tv" else system.id, maxHeight > maxWidth)
            if(hasView) {
                val w=minOf(maxWidth,maxHeight*system.aspect)
                val h=w/system.aspect
                val width = constraints.maxWidth
                val height = constraints.maxHeight
                val sizePx = with(androidx.compose.ui.platform.LocalDensity.current) { IntSize(w.roundToPx(), h.roundToPx()) }
                val base = IntRect(IntOffset((width-sizePx.width)/2, if (height > width) 0 else (height-sizePx.height)/2), sizePx)
                val screen = placement.place(base, width, height)
                val profile=rememberOverlay()
                if (profile.allowsFrame()) {
                    val pivot = if (height > width) screen.bottom + minOf(width*.13f,(height-screen.bottom)*.24f) else null
                    HandheldCase(palette, screen.toRect(), pivot, badge = "SODA   " + system.id.uppercase())
                }
                Box(Modifier.absoluteOffset { screen.topLeft }.size(w,h).themeFrame(palette,profile.allowsFrame() && !palette.pixel)) {
                    var size by remember { mutableStateOf(IntSize.Zero) }
                    AndroidView({ view },Modifier.fillMaxSize().onSizeChanged { size=it })
                    DiscFilter(view,size,filter,system.aspect)
                    if(size.width>0) ScreenOverlay(profile,listOf(IntRect(IntOffset.Zero,size)))
                }
                if (sheet == "position") ScreenMover(placement, base, width, height) { menu("menu") }
            }
            if(ready && sheet.isEmpty()) {
                if(showKeys) DiscControls(system,pad.game,{ i,pressed ->
                    touch=if(pressed) touch or (1 shl i) else touch and (1 shl i).inv()
                }) { source,x,y -> view.sendMotionEvent(source,x,y) }
                if (!television || showKeys) MintButton("菜单",Modifier.align(Alignment.TopCenter).safeDrawingPadding(),fill=panel.copy(alpha=.72f)) { menu("menu") }
                MacroOverlay(macros,null,placement.snap) { macros.track.stop(); menu("macro") }
            } else if(!ready) Label(status,16,Color.White,m=Modifier.align(Alignment.Center).padding(24.dp))
        }
        if(selecting) FilterPicker(filter,{selecting=false}) {
            filter=it
            getSharedPreferences("disc-filters",0).edit().putInt(system.id,it).apply()
        } else when(sheet) {
            "error" -> ConsoleDialog({ finish() }) { ConsolePanel { Label(status); MenuAction("返回游戏库") { finish() } } }
            "map" -> MappingDialog(pad,{ menu("menu") },{ menu("macro") })
            "macro" -> ConsoleDialog({ menu("menu") }) { ConsolePanel {
                MacroPanel(macros) { menu("") }
                MenuAction("返回") { menu("menu") }
            } }
            "menu" -> ConsoleDialog({ menu("") }) { ConsolePanel {
                Label(system.core+" · "+game,18,ink,true,literal=true)
                if(stateBusy) Label("正在处理文件…")
                MenuAction("继续游戏") { menu("") }
                if(system!=PS3) {
                MenuAction("切换槽位 · $slot") { command("切换槽位") }
                MenuAction("快存") { command("快存") }
                MenuAction("快读") { command("快读") }
                }
                MenuAction("滤镜 · "+DisplayFilters.names[filter]) { selecting=true }
                if (!television) MenuAction("移动画面") { menu("position") }
                MenuAction("按键映射") { menu("map") }
                MenuAction("按键宏") { menu("macro") }
                if (!television) MenuAction(if(showKeys) "隐藏触控按键" else "显示触控按键") { showKeys=!showKeys; menu("") }
                MenuAction("返回游戏库") { if(!stateBusy) finish() }
            } }
        }
    }
}
