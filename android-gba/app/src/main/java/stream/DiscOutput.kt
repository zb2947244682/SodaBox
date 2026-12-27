package com.jdjy.stream

import android.app.Activity
import android.app.Presentation
import android.content.Context
import android.graphics.*
import android.hardware.display.DisplayManager
import android.media.ImageReader
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.view.PixelCopy
import android.view.SurfaceView
import android.view.WindowManager
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.unit.IntSize
import com.jdjy.feedback.DisplayFilters
import kotlinx.coroutines.*
import java.io.Closeable
import kotlin.math.roundToInt

internal object DiscAudio {
    init { System.loadLibrary("streamcore") }
    external fun open(path:String):Boolean
    external fun read(buffer:ShortArray):Int
}

// Only the emulator surface is attached to this private display. No screen or microphone capture.
internal class DiscOutput(activity: Activity, aspect: Float, private val host:StreamHost):Closeable {
    private val height=720
    private val width=(height*aspect).roundToInt().coerceAtMost(1280)
    private val reader=ImageReader.newInstance(width,height,PixelFormat.RGBA_8888,3)
    private val display=activity.getSystemService(DisplayManager::class.java).createVirtualDisplay(
        "Soda game",width,height,160,reader.surface,
        DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY or DisplayManager.VIRTUAL_DISPLAY_FLAG_PRESENTATION)
        ?: error("当前系统无法创建串流画面")
    private val presentation=Presentation(activity,display.display)
    private val worker=HandlerThread("Stream display").apply { start() }
    private val handler=Handler(worker.looper)
    private val rgb=IntArray(width*height)
    private val bitmap=Bitmap.createBitmap(width,height,Bitmap.Config.ARGB_8888)
    private val pcm=ShortArray(16384)
    @Volatile private var closed=false

    fun show(surface:SurfaceView) {
        reader.setOnImageAvailableListener({ source ->
            if (!closed) source.acquireLatestImage()?.use { image ->
                val peer=host.link ?: return@use
                if (!peer.wantsFrame()) return@use
                val plane=image.planes[0]
                val bytes=plane.buffer
                if (plane.pixelStride!=4) return@use
                if (plane.rowStride == width*4) peer.encode(bitmap) { bitmap.copyPixelsFromBuffer(bytes) }
                else {
                    // ImageReader rows can include driver padding.
                    val row=IntArray(width)
                    val ints=bytes.order(java.nio.ByteOrder.LITTLE_ENDIAN).asIntBuffer()
                    for(y in 0 until height) {
                        ints.position(y*plane.rowStride/4)
                        ints.get(row)
                        for(x in row.indices) {
                            val v=row[x]
                            rgb[y*width+x]=(v and 0xff00ff00.toInt()) or ((v and 255) shl 16) or ((v ushr 16) and 255)
                        }
                    }
                    peer.video(rgb,width,height)
                }
            }
        },handler)
        presentation.window?.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN)
        presentation.setContentView(surface)
        presentation.show()
        handler.post(object:Runnable {
            override fun run() {
                if (closed) return
                val n=DiscAudio.read(pcm)
                if(n>0) host.link?.audio(pcm,n)
                handler.postDelayed(this,12)
            }
        })
    }

    override fun close() {
        closed=true
        presentation.dismiss()
        display.release()
        handler.post { reader.close();bitmap.recycle();worker.quitSafely() }
    }
}

// Read only the local GL game layer. Avoid capturing menus or re-filtering our own output.
@Composable
internal fun DiscFilter(view:SurfaceView,size:IntSize,mode:Int,aspect:Float) {
    if (mode==0 || size.width==0 || size.height==0) return
    var result by remember(mode,size) { mutableStateOf<Bitmap?>(null) }
    LaunchedEffect(mode,size,view) {
        val processor=FrameFilter(1)
        val height=minOf(size.height,if(DisplayFilters.scale(mode)>1) 384 else 720)
        val width=(height*aspect).roundToInt().coerceAtLeast(1)
        val source=Bitmap.createBitmap(width,height,Bitmap.Config.ARGB_8888)
        val handler=Handler(Looper.getMainLooper())
        while(isActive) {
            if(view.holder.surface.isValid) {
                val done=CompletableDeferred<Int>()
                try { PixelCopy.request(view,source,{done.complete(it)},handler) }
                catch (_:IllegalArgumentException) { done.complete(PixelCopy.ERROR_SOURCE_INVALID) }
                if(done.await()==PixelCopy.SUCCESS) {
                    result=withContext(Dispatchers.Default) {
                        val out=processor.render(source,mode)
                        if(out===source) out.copy(Bitmap.Config.ARGB_8888,false) else out
                    }
                }
            }
            delay(16)
        }
    }
    result?.let { Image(it.asImageBitmap(),null,Modifier.fillMaxSize(),contentScale=ContentScale.FillBounds,
        filterQuality=if(DisplayFilters.smooth(mode)) FilterQuality.Low else FilterQuality.None) }
}
