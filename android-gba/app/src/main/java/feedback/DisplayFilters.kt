package com.jdjy.feedback

internal object DisplayFilters {
    val names = listOf("原始", "GBA 原机校色", "LCD 像素网格", "CRT 复古显像管", "Scale2x 平滑",
        "MMPX 精细", "双线性柔化", "锐利双线性", "xBR 风格圆滑", "帧混合防闪", "Scale3x", "Scale4x", "GBA 柔和色")
    init { System.loadLibrary(emulatorLibrary) }
    external fun applyPixels(mode:Int, source:IntArray, target:IntArray, width:Int, height:Int, screens:Int)
    fun scale(mode:Int) = when(mode) { 2,3,7,10 -> 3; 11 -> 4; 4,5,8 -> 2; else -> 1 }
    fun smooth(mode:Int) = mode==6 || mode==7 || mode==2 || mode==3
}

/** One instance per emulation thread. Never expose an expanded frame to the core. */
internal class FilterFrames(private val screens:Int=1) {
    var scale=1
        private set
    private var output=IntArray(0)
    private var previous=IntArray(0)
    private var lastWidth=0
    private var intermediate=IntArray(0)
    fun reset(){lastWidth=0}
    fun render(source:IntArray,w:Int,h:Int,mode:Int):IntArray {
        require(w>0 && h>0 && h%screens==0 && w.toLong()*h<=source.size)
        val size=w*h
        scale=DisplayFilters.scale(mode)
        if(mode!=9)lastWidth=0
        if(mode==0 || mode==6) return source
        if(size.toLong()*scale*scale>4194304 || maxOf(w,h)*scale>8192) {
            scale=1
            lastWidth=0
            return source
        }
        if(output.size!=size*scale*scale)output=IntArray(size*scale*scale)
        if(mode==9) {
            val blend=lastWidth==w && previous.size==size
            if(previous.size!=size)previous=IntArray(size)
            if(blend) for(i in 0 until size) {
                val a=source[i]
                val b=previous[i]
                output[i]=(a and b)+(((a xor b) and 0x00fefefe) ushr 1)
            }
            source.copyInto(previous,0,0,size)
            lastWidth=w
            if(!blend)return source
        } else if(mode==11){
            if(intermediate.size!=size*4)intermediate=IntArray(size*4)
            DisplayFilters.applyPixels(4,source,intermediate,w,h,screens)
            DisplayFilters.applyPixels(4,intermediate,output,2*w,2*h,screens)
        } else DisplayFilters.applyPixels(mode,source,output,w,h,screens)
        return output
    }
}

/** Reuse the encoder surface. Input overlays must not modify the displayed frame. */
internal class VideoScaler(private val width:Int,private val height:Int) {
    private val target=android.graphics.Bitmap.createBitmap(width,height,android.graphics.Bitmap.Config.ARGB_8888)
    private val canvas=android.graphics.Canvas(target)
    private val bounds=android.graphics.Rect(0,0,width,height)
    private val paint=android.graphics.Paint()
    private val buffer=IntArray(width*height)
    private var source:android.graphics.Bitmap?=null
    fun convert(data:IntArray,w:Int,h:Int,mode:Int):IntArray {
        if(w==width && h==height) {
            data.copyInto(buffer,0,0,buffer.size)
            return buffer
        }
        if(source?.width!=w || source?.height!=h)
            source=android.graphics.Bitmap.createBitmap(w,h,android.graphics.Bitmap.Config.ARGB_8888)
        val bitmap=checkNotNull(source)
        bitmap.setPixels(data,0,w,0,0,w,h)
        paint.isFilterBitmap=DisplayFilters.smooth(mode)
        canvas.drawBitmap(bitmap,null,bounds,paint)
        target.getPixels(buffer,0,width,0,0,width,height)
        return buffer
    }
}
