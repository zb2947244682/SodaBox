package com.jdjy.litebox

import android.media.MediaExtractor
import android.media.MediaFormat
import kotlinx.coroutines.runBlocking
import android.os.ParcelFileDescriptor
import android.util.Log
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import java.util.concurrent.locks.LockSupport
import org.junit.Test

class NdsAudioTest {
    private fun withGame(block:(Long)->Unit) {
        val ctx=InstrumentationRegistry.getInstrumentation().targetContext
        val game=File(ctx.cacheDir,"test.nds")
        check(game.isFile){"Provide a local cartridge in cache/test.nds"}
        val handle=ParcelFileDescriptor.open(game,ParcelFileDescriptor.MODE_READ_ONLY).use {
            DsCore.open(it.fd,it.statSize,byteArrayOf())
        }
        check(handle!=0L)
        try { block(handle) } finally { DsCore.close(handle) }
    }
    @Test fun startup()=withGame { h->
        val track=DsSpeaker()
        val rate=track.rate
        val pixels=IntArray(256*384)
        val audio=ShortArray(4096)
        var frames=0
        var dropped=0
        var partial=0
        var firstSound=-1
        val start=System.nanoTime()
        val count=840
        try {
            repeat(count) { i ->
                val n=DsCore.frame(h,0,-1,1,pixels,audio)
                check(n in 2..audio.size && n%2==0)
                if(firstSound<0 && (0 until n).any{audio[it].toInt()!=0})firstSound=i
                frames+=n/2
                val wrote=track.write(audio,n,false)
                if(wrote!=n){dropped+=(n-wrote)/2;partial++}
                val wait=start+(i+1)*16715100L-System.nanoTime()
                if(wait>0) LockSupport.parkNanos(wait)
            }
            val measured=frames*1e9/(count*16715100L)
            Log.i("NdsAudioQA","frames=$frames fpsRate=$measured sink=$rate dropped=$dropped partial=$partial underruns=${track.underruns} first=$firstSound")
            check(firstSound>=0)
            check(kotlin.math.abs(measured-rate)<15 && dropped==0)
        } finally {track.close()}
    }

    @Test fun speedAndResume()=withGame { h ->
        val pixels=IntArray(256*384)
        val audio=ShortArray(4096)
        DsSpeaker().use { speaker ->
            for(speed in listOf(1,2,4,8,1)) {
                speaker.pause()
                var frames=0
                repeat(30) {
                    val n=DsCore.frame(h,0,-1,speed,pixels,audio)
                    check(n in 2..audio.size && n%2==0)
                    frames+=n/2
                    val copy=audio.copyOf()
                    check(speaker.write(audio,n,it<10)==n)
                    check(audio.contentEquals(copy))
                }
                check(frames in 23900..24250) { "speed=$speed frames=$frames" }
            }
        }
    }

    @Test fun movieAudio()=withGame { h ->
        val ctx=InstrumentationRegistry.getInstrumentation().targetContext
        val pixels=IntArray(256*384)
        val audio=ShortArray(4096)
        repeat(60) { DsCore.frame(h,0,-1,1,pixels,audio) }
        val movie=GameVideo(File.createTempFile("ndsQA",".mp4",ctx.cacheDir),false,null,false,true,androidx.compose.ui.unit.IntSize(512,768))
        val file=try {
            runBlocking {
                val scaler=com.jdjy.feedback.VideoScaler(512,768)
                val start=System.nanoTime()
                repeat(150) { i ->
                    val n=DsCore.frame(h,0,-1,1,pixels,audio)
                    if(i==80)Thread.sleep(280)
                    movie.append(scaler.convert(pixels,256,384,0),true,audio,n)
                    LockSupport.parkNanos(start+(i+1)*16715100L-System.nanoTime())
                }
            }
            movie.finish()
        } catch(t:Throwable) { movie.close(); throw t }
        val extractor=MediaExtractor()
        try {
            extractor.setDataSource(file.path)
            val tracks=(0 until extractor.trackCount).map { extractor.getTrackFormat(it) }
            fun track(type:String)=tracks.single { it.getString(MediaFormat.KEY_MIME)!!.startsWith(type) }
            val a=track("audio/")
            check(a.getInteger(MediaFormat.KEY_SAMPLE_RATE)==48000 && a.getInteger(MediaFormat.KEY_CHANNEL_COUNT)==2)
            val duration=a.getLong(MediaFormat.KEY_DURATION)
            val video=track("video/").getLong(MediaFormat.KEY_DURATION)
            Log.i("NdsAudioQA","AAC=$duration video=$video")
            check(duration in 2400000..2650000 && kotlin.math.abs(duration-video)<200000)
        } finally { extractor.release(); file.delete() }
    }
}
