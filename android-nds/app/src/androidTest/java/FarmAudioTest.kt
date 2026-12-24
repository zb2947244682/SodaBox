package com.jdjy.litebox

import android.os.ParcelFileDescriptor
import androidx.test.platform.app.InstrumentationRegistry
import android.graphics.Bitmap
import java.nio.*
import java.util.concurrent.locks.LockSupport
import org.junit.Test
import org.junit.Assume.assumeTrue

class FarmAudioTest {
    @Test fun intro() {
        val cache=InstrumentationRegistry.getInstrumentation().targetContext.cacheDir
        val ds=cache.resolve("test.nds")
        assumeTrue(ds.isFile)
        val args=InstrumentationRegistry.getArguments()
        val count=args.getString("frames")?.toInt()?:1800
        val h=ParcelFileDescriptor.open(ds,ParcelFileDescriptor.MODE_READ_ONLY).use {
            DsCore.open(it.fd,it.statSize,byteArrayOf())
        }
        check(h!=0L)
        val pixels=IntArray(256*384)
        val audio=ShortArray(4096)
        val buffer=ByteBuffer.allocate(8192).order(ByteOrder.LITTLE_ENDIAN)
        var samples=0L
        val track=if(args.getString("play")=="yes")DsSpeaker() else null
        try {
            cache.resolve("scene.raw").outputStream().buffered().use { out ->
                val start=System.nanoTime()
                repeat(count) { i ->
                    val keys=if(i>=240 && i%90 in 0..5)1 else 0
                    val n=DsCore.frame(h,keys,if(i in 1260..1265) (160 shl 8)+128 else -1,1,pixels,audio)
                    check(n>0 && n%2==0)
                    samples+=n/2
                    track?.write(audio,n,false)
                    buffer.asShortBuffer().put(audio,0,n)
                    out.write(buffer.array(),0,n*2)
                    if(i%150==149) {
                        val bmp=Bitmap.createBitmap(pixels,256,384,Bitmap.Config.ARGB_8888)
                        cache.resolve("scene"+(i+1)+".png").outputStream().use {
                            bmp.compress(Bitmap.CompressFormat.PNG,100,it)
                        }
                        bmp.recycle()
                    }
                    if(track!=null)LockSupport.parkNanos(start+(i+1)*16715100L-System.nanoTime())
                }
            }
            android.util.Log.i("FarmQA","samples=$samples underruns="+track?.underruns)
            check(kotlin.math.abs(samples-count*802.3248)<128)
        } finally {track?.close();DsCore.close(h)}
    }
}
