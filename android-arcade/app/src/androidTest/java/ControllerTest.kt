package com.jdjy.controller

import android.view.KeyEvent
import androidx.test.platform.app.InstrumentationRegistry
import com.jdjy.feedback.*
import org.junit.*
import java.util.UUID

class ControllerTest {
    @Test fun speedPressReset() = kotlinx.coroutines.runBlocking {
        val press = com.jdjy.litebox.SpeedPress(this)
        var resets = 0
        press.down(1) { resets++ }
        check(press.up(1))
        press.down(2) { resets++ }
        press.cancel()
        press.down(3) { resets++ }
        check(!press.up(4))
        kotlinx.coroutines.delay(android.view.ViewConfiguration.getLongPressTimeout().toLong()+150)
        check(resets == 1 && !press.up(3))
        press.down(3) { resets++ }
        check(press.up(3))
    }

    private val ctx = InstrumentationRegistry.getInstrumentation().targetContext
    private val id = "pad:test."+UUID.randomUUID()
    private val file = "test."+UUID.randomUUID()
    private val track = MacroTrack().apply { scope=file }
    private val a = KeyEvent.KEYCODE_BUTTON_A
    private val x = KeyEvent.KEYCODE_BUTTON_X
    private val b = KeyEvent.KEYCODE_BUTTON_B
    private fun pad(layout: PadLayout = PadLayout.GBA) = Controller(ctx,layout,track)

    @After fun cleanup() {
        for (system in listOf("gba","nds")) {
            ctx.getSharedPreferences("stream.input.$system",0).edit()
                .remove(id).remove(id+"other").remove("rom.$file.$id").apply()
            val prefs=ctx.getSharedPreferences("input.$system",0)
            prefs.edit().remove(id).remove("rom.$file.$id").apply()
        }
        ctx.getSharedPreferences(file,0).edit().clear().apply()
    }

    @Test fun tvNavigationClassifiesInputsAndIgnoresSavedMenuBinding() {
        val event = KeyEvent(KeyEvent.ACTION_DOWN,KeyEvent.KEYCODE_DPAD_DOWN)
        event.source = android.view.InputDevice.SOURCE_DPAD
        Assert.assertFalse(event.fromController())
        event.source = android.view.InputDevice.SOURCE_GAMEPAD
        Assert.assertTrue(event.fromController())
        val controller = pad().apply { television = true }
        controller.bind(id,x,"菜单")
        controller.shortcut = { _,_ -> Assert.fail("Gamepad must not open TV menus by default") }
        Assert.assertFalse(controller.dispatch(id,2,x,true))
    }

    @Test fun televisionSeparatesRemoteAndGamepad() {
        val controller = pad().apply { television = true }
        for (code in listOf(KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_CENTER,
            KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE, KeyEvent.KEYCODE_MEDIA_FAST_FORWARD,
            KeyEvent.KEYCODE_MEDIA_REWIND, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_BACK)) {
            Assert.assertFalse(controller.dispatch(keyboard,1,code,true))
            Assert.assertFalse(controller.key(KeyEvent(KeyEvent.ACTION_DOWN,code)))
        }
        Assert.assertTrue(controller.dispatch(id,2,KeyEvent.KEYCODE_DPAD_UP,true))
        Assert.assertTrue(controller.dispatch(id,2,a,true))
        controller.clear()
    }

    @Test fun streamProfilesFollowReceiverDeviceAndSystem() {
        fun receiver(layout: PadLayout) = Controller(ctx,layout,track,streaming=true).apply { television=true }
        pad().bind(id,x,"B")
        val gba=receiver(PadLayout.GBA)
        check(gba.bindings(id)[x]=="B")
        gba.bind(id,x,"A")
        receiver(PadLayout.NDS).bind(id,x,"Start")
        val reconnected=receiver(PadLayout.GBA)
        var mask=0
        reconnected.output={ mask=it }
        check(reconnected.dispatch(id,51,x,true) && mask==1)
        check(reconnected.dispatch(id,51,x,false) && mask==0)
        check(reconnected.dispatch(id,83,x,true) && mask==1)
        check(x !in reconnected.bindings(id+"other"))
        check(receiver(PadLayout.NDS).bindings(id)[x]=="Start")
        check(pad().bindings(id)[x]=="B")
        gba.reset(id)
        check(x !in receiver(PadLayout.GBA).bindings(id))
        check(receiver(PadLayout.NDS).bindings(id)[x]=="Start")
    }

    @Test fun defaultsAndIsolation() {
        val p = pad()
        check(p.bindings(id).values.toSet()==p.game.toSet())
        check(pad(PadLayout.NDS).bindings(id)[x]=="X")
        p.bind(id,x,"快读")
        check(pad().bindings(id)[x]=="快读")
        check(x !in pad().bindings(id+"other"))
        check(pad(PadLayout.NDS).bindings(id)[x]=="X")
        p.bind(id,a,null)
        check(a !in pad().bindings(id))
        p.reset(id)
        check(pad().bindings(id)==p.defaults(id))
    }

    @Test fun shortcutsFireOnceAndDeviceInputsMerge() {
        val p = pad()
        var mask=0
        val actions=mutableListOf<Pair<String,Boolean>>()
        p.output={mask=it}
        p.shortcut={name,down -> actions += name to down}
        p.bind(id,x,"切换槽位")
        p.dispatch(id,1,x,true)
        p.dispatch(id,1,x,true)
        p.dispatch(id,1,x,false)
        check(actions==listOf("切换槽位" to true))
        p.dispatch(id,1,a,true)
        p.dispatch(id,2,a,true)
        p.dispatch(id,1,a,false)
        check(mask==1)
        p.dispatch(id,2,b,true)
        check(mask==3)
        p.clear()
        check(mask==0)
        p.bind(id,-5,"倍速")
        p.dispatch(id,1,-5,true,true)
        p.clear()
        check(actions.takeLast(2)==listOf("倍速" to true,"倍速" to false))
        p.singlePlayer=false
        check(!p.dispatch(id,1,x,true))
    }

    @Test fun simultaneousAndOrdered() {
        val q=Sequences()
        q.press("one",Combo("L+B",listOf(Step(514,1)),true))
        check(q.sample()==514 && q.sample()==514)
        q.release("one")
        check(q.sample()==0)
        q.press("two",Combo("ordered",listOf(Step(512,2),Step(0,1),Step(514,2)),false))
        q.release("two")
        check(List(6){q.sample()}==listOf(512,512,0,514,514,0))
        q.press("three",Combo("overlap",listOf(Step(512,1),Step(514,1)),true))
        check(List(4){q.sample()}==listOf(512,514,514,514))
        q.clear()
        check(q.sample()==0)
    }

    @Test fun comboPersistenceAndDeletion() {
        val setup=PadLayout(file, listOf("A","B"),listOf("BUTTON_A","BUTTON_B"),listOf("Z","X"),file,emptyList())
        try {
            val p=pad(setup)
            val c=Combo("AB",listOf(Step(3,2)),false)
            p.store(listOf(c))
            p.bind(id,x,c.id)
            val next=pad(setup)
            next.dispatch(id,4,x,true)
            check(next.sequences.sample()==3)
            next.store(emptyList())
            check(x !in pad(setup).bindings(id))
        } finally { ctx.getSharedPreferences("input.$file",0).edit().clear().apply() }
    }

    @Test fun recordedBindingFollowsMacroAcrossRenameAndRemoval() {
        val storage=ctx.getSharedPreferences(file,0)
        val m=Macros(storage)
        m.load(file)
        m.track.capture()
        m.track.sample(514)
        m.track.sample(0)
        m.track.stop()
        val saved=KeyMacro("LB",checkNotNull(m.track.draft))
        m.save(listOf(KeyMacro("another",listOf(1)),saved))
        val p=Controller(ctx,PadLayout.GBA,m.track)
        p.bind(id,a,"macro."+saved.uid)
        m.save(listOf(saved.copy(name="rename")))
        m.load(file)
        p.dispatch(id,1,a,true)
        check(m.track.sample(0)==514)
        p.dispatch(id,1,a,false)
        m.load(file+"other")
        check(p.bindings(id)[a]=="A")
        m.load(file)
        m.save(emptyList())
        check(p.bindings(id)[a]=="A")
    }
}
