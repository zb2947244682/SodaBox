package com.jdjy.stream

import android.graphics.Bitmap
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.jdjy.feedback.DisplayFilters
import com.jdjy.feedback.FilterFrames
import com.jdjy.rapidgba.*

@Composable
internal fun FilterPicker(selected:Int, close:()->Unit, choose:(Int)->Unit) {
    ConsoleDialog(close,scrollContent=false) {
        Column(Modifier.widthIn(max=520.dp).verticalScroll(rememberScrollState()).padding(12.dp),
            verticalArrangement=Arrangement.spacedBy(6.dp)) {
            Label("画面滤镜",20,ink,true)
            DisplayFilters.names.forEachIndexed { index,name ->
                TvButton((if(index==selected) "✓  " else "") + mintText(name), index==selected) {
                    choose(index)
                    close()
                }
            }
            TvButton("返回",click=close)
        }
    }
}

// Limit expanded frames to 1.5 megapixels to bound live filtering cost.
internal class FrameFilter(private val screens:Int) {
    private val engine=FilterFrames(screens)
    private var pixels=IntArray(0)
    fun render(original:Bitmap, mode:Int):Bitmap {
        if (mode==0 || mode==6) { engine.reset(); return original }
        val factor=DisplayFilters.scale(mode)
        val shrink=minOf(1.0, kotlin.math.sqrt(1572864.0 / original.width / original.height) / factor)
        val w=(original.width*shrink).toInt().coerceAtLeast(1)
        val h=(original.height*shrink/screens).toInt().coerceAtLeast(1)*screens
        val input=if(w==original.width && h==original.height) original else Bitmap.createScaledBitmap(original,w,h,true)
        if(pixels.size!=w*h) pixels=IntArray(w*h)
        input.getPixels(pixels,0,w,0,0,w,h)
        val result=engine.render(pixels,w,h,mode)
        return Bitmap.createBitmap(result,w*engine.scale,h*engine.scale,Bitmap.Config.ARGB_8888)
    }
}
