package com.jdjy.theme

import android.graphics.Bitmap
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Canvas
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.CanvasDrawScope
import androidx.compose.ui.unit.*
import androidx.test.platform.app.InstrumentationRegistry
import com.jdjy.litebox.DsGeometry
import com.jdjy.rapidgba.hingeY
import com.jdjy.rapidgba.lcdBounds
import org.junit.Test
import java.io.File

class CaseTest {
    @Test fun shellsFollowBothScreens() {
        val ctx = InstrumentationRegistry.getInstrumentation().targetContext
        val decal=printArt(android.graphics.BitmapFactory.decodeResource(ctx.resources,com.jdjy.rapidgba.R.drawable.orbit).asImageBitmap())
        val snapshot = InstrumentationRegistry.getArguments().getString("preview") == "yes"
        for (spec in ThemeCatalog.all(ctx)) for (wide in listOf(false,true)) {
            val w = if (wide) 800 else 360
            val h = if (wide) 360 else 800
            val bitmap = Bitmap.createBitmap(w,h,Bitmap.Config.ARGB_8888)
            val canvas = Canvas(bitmap.asImageBitmap())
            for (mode in -1..3) for (dark in listOf(false,true)) for (zoom in -1..0) {
                val style = ResolvedTheme(spec,dark,ThemeWindow(w,h,false,if (mode < 0) "gba" else "nds"))
                val ds = if (mode < 0) null else DsGeometry(w.toFloat(),h.toFloat(),mode,zoom=zoom)
                val lcd = ds?.top ?: lcdBounds(w,h,zoom < 0,zoom=zoom).toRect()
                val pivot = when {
                    ds == null -> if (wide) null else hingeY(w,h)
                    ds.joined || ds.sideBySide -> ds.space
                    else -> ds.stripStart + ds.hinge*.742f
                }
                bitmap.eraseColor(0)
                CanvasDrawScope().draw(Density(1f),LayoutDirection.Ltr,canvas,Size(w.toFloat(),h.toFloat())) {
                    drawCase(style,lcd,pivot,ds?.bottom,ds?.joined == true,decal=decal)
                    for (r in listOfNotNull(lcd,ds?.bottom)) drawRect(androidx.compose.ui.graphics.Color.Black,r.topLeft,r.size)
                }
                val colors = mutableSetOf<Int>()
                for (x in 0 until w step 3) for (y in 0 until h step 3) colors += bitmap.getPixel(x,y)
                check(colors.size > 6)
                if (snapshot && zoom == -1 && mode in -1..0) {
                    File(ctx.cacheDir,"case-${spec.folder}-$w-$mode-$dark.png").outputStream().use {
                        bitmap.compress(Bitmap.CompressFormat.PNG,100,it)
                    }
                }
            }
            bitmap.recycle()
        }
    }
}
