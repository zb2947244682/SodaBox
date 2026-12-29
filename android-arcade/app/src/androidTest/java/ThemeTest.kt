package com.jdjy.theme

import android.content.Intent
import android.graphics.BitmapFactory
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Test

class ThemeTest {
    private val context=InstrumentationRegistry.getInstrumentation().targetContext
    private val themes=ThemeCatalog.all(context)
    private fun contrast(a:Color,b:Color):Float {
        val x=a.luminance()+.05f
        val y=b.luminance()+.05f
        return maxOf(x,y)/minOf(x,y)
    }

    @Test fun coverAndAvatarSlots() {
        fun dimensions(key:String,square:Boolean) {
            val options=BitmapFactory.Options().apply { inJustDecodeBounds=true }
            context.assets.open("arcade/$key.webp").use { BitmapFactory.decodeStream(it,null,options) }
            check(options.outWidth>0 && if(square) options.outWidth==options.outHeight
                else options.outWidth*2==options.outHeight*3) { key }
        }
        for(i in 0..79) dimensions("game$i",false)
        for(i in 0..19) dimensions(com.jdjy.rapidgba.localCoverKey(i),false)
        for(i in 0..15) dimensions("avatar$i",true)
    }

    @Test fun singleThemeAndRetiredAssets() {
        check(themes.single().id=="soda.orbit")
        check(context.assets.list("themes")!!.toList()==listOf("orbit"))
        check(context.assets.list("themes/orbit")!!.toList()==listOf("theme.json"))
        check(BitmapFactory.decodeResource(context.resources,com.jdjy.rapidgba.R.drawable.orbit).hasAlpha())
    }

    @Test fun builtinsAndLegacySelection() {
        for (id in listOf("MINT","soda.alloy","missing",null))
            check(ThemeCatalog.find(themes,id)===themes.single())
        val intent=Intent().themeSnapshot(context)
        check(intent.hasExtra("appearance") && intent.hasExtra("skin") && intent.hasExtra("language"))
    }

    @Test fun dayNightAcrossWindowsAndPlatforms() {
        for (spec in themes) for (platform in listOf("gba","nds","psp","ps2","ps3","psx","nes","sfc")) {
            for (window in listOf(ThemeWindow(360,720,false,platform),ThemeWindow(820,390,false,platform),
                ThemeWindow(800,1200,false,platform),ThemeWindow(1280,800,false,platform),ThemeWindow(960,540,true,platform))) {
                val light=ResolvedTheme(spec,false,window)
                val dark=ResolvedTheme(spec,true,window)
                check(dark.canvas.luminance()<light.canvas.luminance())
                for (style in listOf(light,dark)) {
                    check(contrast(style.text,style.surface)>=4.5f && contrast(style.onPrimary,style.primary)>=4.5f) { spec.id }
                    check(style.face!=style.turbo)
                    if(window.tv) check(style.ring>=4)
                }
            }
        }
    }

    @Test fun badFieldsAndOverrideOrder() {
        val spec=ThemeCatalog.fallback.copy(base=mapOf("radius" to "-10","key" to "bad"),
            variants=mapOf("dark" to mapOf("radius" to "5"),"tv" to mapOf("radius" to "12"),
                "tv.dark" to mapOf("radius" to "15"),"nds.dark" to mapOf("radius" to "17")))
        val plain=ResolvedTheme(spec,false,ThemeWindow(320,640,false,"gba"))
        check(plain.radius==0 && plain.key==Color(0xffffbfdc))
        check(ResolvedTheme(spec,true,ThemeWindow(960,540,true,"nds")).radius==17)
    }
}
