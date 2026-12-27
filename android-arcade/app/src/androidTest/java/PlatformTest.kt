package com.jdjy.arcade

import com.jdjy.litebox.*
import com.jdjy.rapidgba.streamGames
import com.jdjy.arcade.nds.NdsPlatform
import org.junit.Test
import kotlin.math.abs

class PlatformTest {
    @Test fun routesAndFormatsAreUnique() {
        check(platforms.distinctBy { it.id }.size == platforms.size)
        val formats = platforms.filterIsInstance<LocalPlatform>().flatMap { it.extensions }
        check(formats.count { it=="iso" } == 4)
        check(platforms.filter { "iso" in it.extensions } == listOf(PSP,PS2,PSX,PS3))
        check(NES.accepts("demo.NES") && SFC.accepts("demo.smc"))
        check(PSX.accepts("disc.cue") && PS3.accepts("PS3_DISC.SFB"))
        for(p in platforms.filterIsInstance<DiscPlatform>()) {
            val layout=discLayout(p)
            check(layout.buttons.size==p.positions.size && layout.defaults(false).values.containsAll(layout.buttons))
        }
        check(PSP.accepts("A.PBP") && !PS2.accepts("A.PBP"))
        check(PS2.accepts("B.ISZ") && !PSP.accepts("B.ISZ"))
        check(!PSP.accepts("../A.iso") && !PS2.accepts(".iso"))
        check("nds" in NdsPlatform.extensions && "gba" !in NdsPlatform.extensions)
        check(validTitle("Demo.NDS") && !validTitle("../Demo.nds") && !validTitle("Demo.gba"))
    }

    @Test fun gameRootAndSharedShelf() = kotlinx.coroutines.runBlocking {
        val ctx=androidx.test.platform.app.InstrumentationRegistry.getInstrumentation().targetContext
        val root=java.io.File(ctx.cacheDir,java.util.UUID.randomUUID().toString())
        val settings=ctx.getSharedPreferences("arcade",0)
        val oldRoot=settings.getString("root",null)
        val old=platforms.associate { it.id to (ctx.shelf(it.id).getString("tree",null) to ctx.shelf(it.id).getString("last",null)) }
        try {
            ctx.shelf("gba").edit().putString("tree","content://library/old").apply()
            ctx.prepareRoot(root,false)
            check(ctx.shelf("gba").getString("tree",null)=="content://library/old")
            ctx.prepareRoot(root,true)
            for(p in platforms) check(ctx.platformRoot(p.id).isDirectory)
            val gba=java.io.File(ctx.platformRoot("gba"),"Test.gba").apply { writeBytes(ByteArray(512)) }
            check(com.jdjy.rapidgba.scanFolder(ctx.contentResolver,ctx.platformTree("gba")).single().name==gba.name)
            java.io.File(ctx.platformRoot("nds"),"Demo.nds").writeBytes(ByteArray(512))
            check(NdsPlatform.scan(ctx,ctx.platformTree("nds")).single().name=="Demo.nds")
            java.io.File(ctx.platformRoot("psp"),"Test.iso").writeBytes(ByteArray(800))
            val source=PSP.scan(ctx,ctx.platformTree("psp")).single()
            check(ctx.streamGames(com.jdjy.arcade.gba.GbaPlatform).single().playerIntent(ctx, "test") == null)
            for (platform in listOf(NdsPlatform, PSP).filter { it.unavailable() == null }) {
                val item = ctx.streamGames(platform).single()
                val intent = requireNotNull(item.playerIntent(ctx, "scanned"))
                check(intent.data == item.game.uri && intent.getBooleanExtra("stream", false))
                check(intent.getStringExtra(com.jdjy.stream.STREAM_CODE) == "scanned")
            }
            val dest=ctx.platformTree("ps2")
            PS2.importFile(ctx,dest,source.uri) { false }
            check(PS2.scan(ctx,dest).single().bytes==800L)
            check(runCatching { PS2.importFile(ctx,dest,source.uri) { false } }.isFailure)
            check(PS2.scan(ctx,dest).single().bytes==800L)
        } finally {
            settings.edit().putString("root",oldRoot).commit()
            for((id,values) in old) ctx.shelf(id).edit().putString("tree",values.first).putString("last",values.second).commit()
            root.deleteRecursively()
        }
        Unit
    }

    @Test fun screensStayInsideThePlayArea() {
        for ((w,h) in listOf(720f to 1440f,1440f to 720f,1200f to 800f,800f to 1200f,1920f to 1080f)) {
            for(mode in 0..3) for (zoom in -1..5) {
                val g = DsGeometry(w,h,mode,zoom=zoom)
                for (r in listOf(g.top,g.bottom)) {
                    check(r.left >= -.01f && r.right <= w+.01f && r.top >= -.01f && r.bottom <= g.space+.01f)
                    check(abs(r.height - r.width * .75f) < .01f)
                }
                if (w>h && mode!=3) check(g.top.right <= g.bottom.left)
                else check(g.top.bottom <= g.bottom.top+.01f)
                if (g.sideBySide) {
                    check(g.keys.size == 17)
                    for ((i, key) in g.keys.withIndex()) check(g.keys.drop(i+1).none { key.rect.overlaps(it.rect) })
                }
                check(g.keys.all { it.rect.top >= g.space-.01f && it.rect.bottom <= h+.01f })
            }
        }
    }

    @Test fun statesRequireMatchingGame() {
        val id = ByteArray(32) { it.toByte() }
        val bytes = ByteArray(4096) { (it*7).toByte() }
        val packed = dsState(bytes,id)
        check(unpackState(packed,id).contentEquals(bytes))
        check(runCatching { unpackState(packed,ByteArray(32)) }.isFailure)
    }
}
