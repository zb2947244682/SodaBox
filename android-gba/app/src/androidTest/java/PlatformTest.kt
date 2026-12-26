package com.jdjy.arcade

import com.jdjy.litebox.*
import com.jdjy.arcade.nds.NdsPlatform
import org.junit.Test
import kotlin.math.abs

class PlatformTest {
    @Test fun routesAndFormatsAreUnique() {
        check(platforms.distinctBy { it.id }.size == platforms.size)
        val formats = platforms.filterIsInstance<LocalPlatform>().flatMap { it.extensions }
        check(formats.distinct().size == formats.size)
        check("nds" in NdsPlatform.extensions && "gba" !in NdsPlatform.extensions)
        check(validTitle("Demo.NDS") && !validTitle("../Demo.nds") && !validTitle("Demo.gba"))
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
