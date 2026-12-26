package com.jdjy.litebox

import android.os.ParcelFileDescriptor
import android.view.KeyEvent
import androidx.test.platform.app.InstrumentationRegistry
import com.jdjy.feedback.*
import org.junit.Test
import java.io.File

class NdsStandaloneTest {
    private val ctx = InstrumentationRegistry.getInstrumentation().targetContext
    @Test fun inputProfiles() {
        val id = "pad:test."+java.util.UUID.randomUUID()
        val controls = com.jdjy.controller.Controller(ctx,com.jdjy.controller.PadLayout.NDS,MacroTrack())
        val saved = controls.bindings("keyboard")
        check(controls.defaults(id)[KeyEvent.KEYCODE_BUTTON_A]=="A")
        check(controls.defaults("keyboard")[KeyEvent.KEYCODE_Z]=="A")
        try {
            controls.bind(id,KeyEvent.KEYCODE_BUTTON_A,"X")
            val restored = com.jdjy.controller.Controller(ctx,com.jdjy.controller.PadLayout.NDS,MacroTrack())
            check(restored.bindings(id)[KeyEvent.KEYCODE_BUTTON_A]=="X" && restored.bindings("keyboard")==saved)
        } finally { ctx.getSharedPreferences("input.nds",0).edit().remove(id).apply() }
        val m=MacroTrack()
        m.capture()
        m.sample(3072)
        m.stop()
        check(m.draft?.first()==3072)
        check(DsDelete.SAVE.accepts("abc","abc.auto.state"))
        check(!DsDelete.SAVE.accepts("abc","abc2.auto.state"))
    }

    @Test fun ramAndRewind() {
        val file=File(ctx.cacheDir,"test.nds")
        org.junit.Assume.assumeTrue(file.isFile)
        val h=ParcelFileDescriptor.open(file,ParcelFileDescriptor.MODE_READ_ONLY).use {
            DsCore.open(it.fd,it.statSize,byteArrayOf())
        }
        check(h!=0L)
        try {
            val pixels=IntArray(256*384)
            val sound=ShortArray(4096)
            repeat(10){check(DsCore.frame(h,0,-1,1,pixels,sound)>=0)}
            val state=requireNotNull(DsCore.dump(h,true))
            val point=compressPoint(10,IntArray(128*192),state)
            val address=0x023ffffc
            check(!GbaNative.write(h,address+1,4,0))
            check(GbaNative.write(h,address,4,23456789))
            val ram=requireNotNull(GbaNative.ram(h))
            check(searchRam(null,ram,4,Match.EXACT,23456789).offsets.contains(0x3ffffc))
            check(GbaNative.cheats(h,arrayOf("023FFFFC:12345678","123FFFFC 00001234"))==0)
            check(GbaNative.cheats(0,arrayOf("02400000:FF"))==1)
            check(GbaNative.cheats(h,emptyArray())==0)
            check(DsCore.restore(h,point.unpack()))
        } finally { DsCore.close(h) }
    }
}
