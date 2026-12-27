package com.jdjy.overlay

import android.content.Context
import android.graphics.BitmapFactory
import android.net.Uri
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.*
import kotlinx.coroutines.*
import java.io.*
import java.util.zip.ZipFile
import kotlin.math.*

internal enum class Mask { OFF, LCD, LINES, CRT, BEZEL, CUSTOM }
internal data class Layer(val image:ImageBitmap, val full:Boolean=false,
    val x:Float=0f,val y:Float=0f,val w:Float=1f,val h:Float=1f)

private const val maxBytes = 24 * 1024 * 1024
private fun InputStream.copyLimited(out:OutputStream,limit:Int) {
    val buf=ByteArray(16384)
    var total=0
    while(true) {
        val n=read(buf)
        if(n<0) break
        total+=n
        require(total<=limit)
        out.write(buf,0,n)
    }
}

private fun decode(stream:InputStream):ImageBitmap {
    val bytes=ByteArrayOutputStream().also { stream.copyLimited(it,12*1024*1024) }.toByteArray()
    val options=BitmapFactory.Options().apply { inJustDecodeBounds=true }
    BitmapFactory.decodeByteArray(bytes,0,bytes.size,options)
    require(options.outMimeType=="image/png" && options.outWidth in 1..8192 &&
        options.outHeight in 1..8192 && options.outWidth.toLong()*options.outHeight<=16777216)
    options.inJustDecodeBounds=false
    while(max(options.outWidth,options.outHeight)/options.inSampleSize.coerceAtLeast(1)>2560)
        options.inSampleSize=options.inSampleSize.coerceAtLeast(1)*2
    return requireNotNull(BitmapFactory.decodeByteArray(bytes,0,bytes.size,options)).asImageBitmap()
}

// Only static image layers. Resolve paths inside the archive, never on the filesystem.
internal fun loadLayer(file:File,portrait:Boolean):Layer {
    if(file.inputStream().use { it.read() }==137) return Layer(file.inputStream().use(::decode))
    ZipFile(file).use { zip ->
        require(zip.size() in 1..512)
        val entries=zip.entries().asSequence().filterNot { it.isDirectory }.associateBy {
            it.name.replace('\\','/').lowercase()
        }
        val cfg=entries.keys.firstOrNull { it.endsWith(".cfg") } ?: error("CFG")
        val text=ByteArrayOutputStream()
        zip.getInputStream(entries.getValue(cfg)).use { it.copyLimited(text,256*1024) }
        val settings=text.toString("UTF-8").removePrefix("\uFEFF").lineSequence()
            .map { it.substringBefore('#') }.filter { '=' in it }
            .associate { it.substringBefore('=').trim().lowercase() to it.substringAfter('=').trim().trim('"') }
        val pages=(0 until (settings["overlays"]?.toIntOrNull()?:1).coerceIn(1,64))
            .mapNotNull { i ->
                val prefix="overlay"+i+"_"
                val ref=settings[prefix+"overlay"]?.replace('\\','/')?.lowercase() ?: return@mapNotNull null
                val path=java.nio.file.Paths.get(cfg.substringBeforeLast('/',""),ref).normalize().toString()
                if(!path.endsWith(".png") || path !in entries) return@mapNotNull null
                val name=settings[prefix+"name"].orEmpty().lowercase()+" "+ref
                val score=when {
                    "portrait" in name || "vertical" in name -> if(portrait) 2 else 0
                    "landscape" in name || "horizontal" in name -> if(portrait) 0 else 2
                    else -> 1
                }
                Triple(prefix,path,score)
            }
        val (prefix,path)=pages.maxByOrNull { it.third } ?: error("PNG")
        val rect=(settings[prefix+"rect"]?:"0,0,1,1").split(',').map { it.trim().toFloat() }
        require(rect.size==4 && rect.all { it in -8f..8f } && rect[2]>0 && rect[3]>0)
        val full=settings[prefix+"full_screen"]?.lowercase() in listOf("true","1")
        val image=zip.getInputStream(entries.getValue(path)).use(::decode)
        return Layer(image,full,rect[0],rect[1],rect[2],rect[3])
    }
}

internal class OverlayProfile(private val context:Context) {
    private val prefs=context.getSharedPreferences("screenOverlays",0)
    private val file=File(context.filesDir,"user-overlay.bin")
    var mode by mutableStateOf(Mask.entries.firstOrNull { it.name==prefs.getString("mode",null) } ?: Mask.OFF)
        private set
    var opacity by mutableIntStateOf(prefs.getInt("opacity",60).coerceIn(5,100))
        private set
    var full by mutableStateOf(prefs.getBoolean("full",false))
        private set
    var installed by mutableStateOf(file.isFile)
        private set
    var layer by mutableStateOf<Layer?>(null)
        private set
    var busy by mutableStateOf(false)
        private set
    var failed by mutableStateOf(false)
        private set
    var revision by mutableIntStateOf(0)
        private set

    fun change(value:Mask=mode,alpha:Int=opacity,screen:Boolean=full) {
        snapshot(value,alpha,screen)
        prefs.edit().putString("mode",mode.name).putInt("opacity",opacity).putBoolean("full",full).apply()
    }

    // Runtime processes read the launch snapshot without writing the host preferences.
    fun snapshot(value: Mask, alpha: Int, screen: Boolean) {
        mode=value
        opacity=alpha.coerceIn(5,100)
        full=screen
    }

    suspend fun refresh(portrait:Boolean) {
        if(mode!=Mask.CUSTOM || !installed) { layer=null; return }
        try {
            layer=withContext(Dispatchers.IO) { loadLayer(file,portrait) }
            failed=false
        } catch(e:CancellationException) { throw e }
        catch(_:Exception) { layer=null; failed=true }
    }

    suspend fun install(uri:Uri) {
        if(busy) return
        busy=true
        try {
            withContext(Dispatchers.IO) {
                val temp=File.createTempFile("overlay-",".tmp",context.filesDir)
                try {
                    context.contentResolver.openInputStream(uri)!!.use { input ->
                        temp.outputStream().use { input.copyLimited(it,maxBytes) }
                    }
                    loadLayer(temp,false)
                    loadLayer(temp,true)
                    ensureActive()
                    check(temp.renameTo(file))
                } finally { temp.delete() }
            }
            installed=true
            failed=false
            revision++
            change(Mask.CUSTOM,screen=false)
        } catch(e:CancellationException) { throw e }
        catch(_:Exception) { failed=true }
        finally { busy=false }
    }

    fun remove() {
        if(busy) return
        if(mode==Mask.CUSTOM) change(Mask.OFF)
        installed=!file.delete() && file.exists()
        failed=installed
        layer=null
    }
}

@Composable
internal fun rememberOverlay():OverlayProfile {
    val context=LocalContext.current.applicationContext
    val profile=remember(context) { OverlayProfile(context) }
    val config=androidx.compose.ui.platform.LocalConfiguration.current
    val portrait=config.screenHeightDp>config.screenWidthDp
    LaunchedEffect(profile.mode,profile.revision,portrait) { profile.refresh(portrait) }
    return profile
}

// Independent of emulation, controls and aspect ratio. A dual-screen host passes two
// viewports; a full-screen layer is composited once, below all interactive controls.
@Composable
internal fun ScreenOverlay(profile:OverlayProfile,viewports:List<IntRect>,modifier:Modifier=Modifier) {
    val mode=profile.mode
    if(mode==Mask.OFF) return
    val layer=profile.layer
    val alpha=profile.opacity/100f
    Canvas(modifier.fillMaxSize()) {
        fun drawLayer(area:IntRect,image:Layer) {
            drawImage(image.image,dstOffset=IntOffset(area.left+(image.x*area.width).roundToInt(),
                area.top+(image.y*area.height).roundToInt()),
                dstSize=IntSize((image.w*area.width).roundToInt().coerceAtLeast(1),
                    (image.h*area.height).roundToInt().coerceAtLeast(1)),alpha=alpha)
        }
        if(mode==Mask.CUSTOM && layer!=null && (layer.full || profile.full)) {
            drawLayer(IntRect(0,0,size.width.toInt(),size.height.toInt()),layer)
            return@Canvas
        }
        for(r in viewports) {
            val x=r.left.toFloat(); val y=r.top.toFloat()
            val w=r.width.toFloat(); val h=r.height.toFloat()
            val step=max(3f,(min(w,h)/160f).roundToInt().toFloat())
            clipRect(x,y,x+w,y+h) {
                if(mode==Mask.CUSTOM && layer!=null) drawLayer(r,layer)
                if(mode==Mask.LCD || mode==Mask.LINES || mode==Mask.CRT) {
                    val color=Color.Black.copy(alpha=alpha*if(mode==Mask.LCD) .48f else .72f)
                    var pos=0f
                    while(pos<h) {
                        drawLine(color,Offset(x,y+pos),Offset(x+w,y+pos),if(mode==Mask.LINES) step*.35f else 1f)
                        pos+=step
                    }
                    if(mode==Mask.LCD) {
                        pos=0f
                        while(pos<w) { drawLine(color,Offset(x+pos,y),Offset(x+pos,y+h)); pos+=step }
                    }
                }
                if(mode==Mask.CRT) drawRect(Brush.radialGradient(
                    listOf(Color.Transparent,Color.Transparent,Color.Black.copy(alpha=alpha*.8f)),
                    Offset(x+w/2,y+h/2),hypot(w,h)/2),Offset(x,y),Size(w,h))
                if(mode==Mask.BEZEL) {
                    drawRect(Color(0xff12202e).copy(alpha=alpha),Offset(x,y),Size(w,h),style=Stroke(step*4))
                    drawRect(Color(0xff89ffce).copy(alpha=alpha),Offset(x+step,y+step),
                        Size(max(0f,w-2*step),max(0f,h-2*step)),style=Stroke(max(1f,step/2)))
                }
            }
        }
    }
}
