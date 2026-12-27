package com.jdjy.stream

import android.graphics.Bitmap
import com.jdjy.feedback.DisplayFilters
import org.junit.*
import java.util.concurrent.*

class StreamTest {
    @Test fun scannerOnlyAcceptsDisplayOffers() {
        val code = "soda-play:1:192.168.1.2:4000:" + "A".repeat(43) + ":" + "b".repeat(32)
        Assert.assertEquals(4000, parseDisplayOffer(code).port)
        for (invalid in listOf("litegba-link://1234", code.dropLast(1), code.replace(":4000:", ":0:"),
            code.replace("192.168.1.2", "127.0.0.1"), code.dropLast(1) + "!")) {
            Assert.assertTrue(runCatching { parseDisplayOffer(invalid) }.isFailure)
        }
    }

    @Test fun allFiltersRender() {
        val image=Bitmap.createBitmap(240,160,Bitmap.Config.ARGB_8888)
        val filter=FrameFilter(1)
        Assert.assertTrue(DisplayFilters.names.size>=13)
        for (mode in DisplayFilters.names.indices) {
            val output=filter.render(image,mode)
            Assert.assertEquals(240*DisplayFilters.scale(mode),output.width)
            Assert.assertEquals(160*DisplayFilters.scale(mode),output.height)
        }
    }

    @Test fun pairingRejectsWrongTokenThenConnects() {
        Offer().use { offer ->
            val accept=FutureTask { offer.accept() }
            Thread(accept).start()
            val invalid=offer.code.dropLast(1)+if(offer.code.last()=='a') "b" else "a"
            Assert.assertTrue(runCatching { connectDisplay(invalid,"gba").close() }.isFailure)
            connectDisplay(offer.code,"gba").use {
                val (peer,system)=accept.get(6,TimeUnit.SECONDS)
                peer.use { Assert.assertEquals("gba",system) }
            }
        }
    }
}
