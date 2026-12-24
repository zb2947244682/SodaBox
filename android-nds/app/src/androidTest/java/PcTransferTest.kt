package com.jdjy.litebox

import android.net.Uri
import androidx.test.platform.app.InstrumentationRegistry
import kotlinx.coroutines.runBlocking
import org.junit.Test
import org.junit.Assume.assumeTrue
import java.net.Socket

class PcTransferTest {
    @Test fun typedTransferCodes() {
        for (type in com.jdjy.transfer.DataKind.entries)
            check(com.jdjy.transfer.dataKind(type.prefix+"test") == type)
        check(com.jdjy.transfer.dataKind("https://example.com/liteapk://") == null)
        for (text in listOf("已读取 · 槽位 9","槽位为空","滤镜 · 原始","即时存档读取失败")) {
            check(com.jdjy.feedback.gameStripHint(text,true,false)==text)
            check(com.jdjy.feedback.gameStripHint(text,false,false).isEmpty())
            check(com.jdjy.feedback.gameStripHint(text,true,true).isEmpty())
        }
        for (c in consoles) for (zip in listOf("", "-zip")) for (direction in listOf("get","put")) {
            val raw = "sodagame://v2/192.168.1.4/00123456/${c.id}$zip/$direction"
            val t = requireNotNull(gameTicket(raw))
            check(t.console == c && t.zip == zip.isNotEmpty() && t.receiving == (direction == "get"))
            check(t.pin == "00123456" && gameTicket(raw + "/more") == null)
            check(gameTicket(raw.replace("192.168","999.168")) == null)
        }
        check(gameTicket("liteapk://192.168.1.4/00123456/gba/get") == null)
    }

    @Test fun sharedFilters(){
        for((w,h) in listOf(1 to 1, 23 to 17,240 to 160,256 to 384,480 to 272)){
            val split=h==384
            val frames=com.jdjy.feedback.FilterFrames(if(split)2 else 1)
            val input=IntArray(w*h){if(split && it>=w*h/2)0xffeeeeee.toInt() else 0xff111111.toInt()}
            for(mode in com.jdjy.feedback.DisplayFilters.names.indices) {
                val output=frames.render(input,w,h,mode)
                check(output.size==input.size*frames.scale*frames.scale)
                check(output.all{it ushr 24==255})
                if(split && mode in listOf(4,5,7,8,10,11)){
                    check(output[output.size/2-1]==input.first() && output[output.size/2]==input.last())
                }
            }
            frames.render(input,w,h,9)
            check(frames.render(IntArray(w*h){-1},w,h,9)[0]==0xff888888.toInt())
        }
    }
    @Test fun checkPlatforms() {
        for(c in consoles+apkChannel) {
            for(ext in c.formats.split(' '))check(c.accepts("合法游戏."+ext))
            check(!c.accepts("../name."+c.formats.split(' ').first()))
            if(c!=apkChannel)check(!c.accepts("a.apk"))
        }
    }
    @Test fun rejectOtherPlatforms() { check(gameTicket("sodagame://v2/192.168.1.4/00123456/gba/get")==null) }
}
