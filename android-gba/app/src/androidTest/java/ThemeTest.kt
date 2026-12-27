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

    @Test fun artworkPack() {
        val spec=ThemeCatalog.find(themes,"soda.tiga")
        val path=checkNotNull(ResolvedTheme(spec,true,ThemeWindow(390,780,false,"gba")).artPath)
        val files=context.assets.list(path).orEmpty().toSet()
        for(window in listOf(ThemeWindow(360,720,false,"gba"),ThemeWindow(960,600,false,"nds"),ThemeWindow(1280,720,true,"psp")))
            for(dark in listOf(true,false)) {
                val theme=ResolvedTheme(spec,dark,window)
                check(theme.displayFont=="smiley")
                check(theme.artAliases.keys.containsAll(listOf("home","find","lib","net","me")))
                for(role in theme.artAliases.values) check("$role.webp" in files)
            }
        for(role in "a b turbo_a turbo_b dpad key_start key_select frame_panel frame_active frame_lcd title_picks title_all nav_home nav_find nav_lib nav_net nav_me wing badge lens radio".split(" "))
            check("$role.webp" in files) { role }
        var pixels=0L
        for(name in files) {
            val image=context.assets.open("$path/$name").use { checkNotNull(BitmapFactory.decodeStream(it)) }
            check(image.hasAlpha() && image.width in 16..512 && image.height in 16..512) { name }
            pixels+=image.width*image.height
            image.recycle()
        }
        check(pixels<4000000)
    }

    @Test fun builtinsAndLegacySelection() {
        for (id in listOf("MINT","BERRY","OCEAN","soda.alloy","soda.tiga"))
            check(ThemeCatalog.find(themes,id).id==id)
        check(ThemeCatalog.find(themes,"missing").id=="MINT")
        val intent=Intent().themeSnapshot(context)
        check(intent.hasExtra("appearance") && intent.hasExtra("skin") && intent.hasExtra("language"))
        for (spec in themes) {
            val theme=ResolvedTheme(spec,false,ThemeWindow(390,780,false,"gba"))
            theme.wallpaper?.let { path ->
                val options=BitmapFactory.Options().apply { inJustDecodeBounds=true }
                context.assets.open(path).use { BitmapFactory.decodeStream(it,null,options) }
                check(options.outWidth in 1..2048 && options.outHeight in 1..2048)
            }
        }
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
        val spec=ThemeCatalog.fallback.copy(base=mapOf("radius" to "-10","wallpaper" to "../oops.webp","key" to "bad"),
            variants=mapOf("dark" to mapOf("radius" to "5"),"tv" to mapOf("radius" to "12"),
                "tv.dark" to mapOf("radius" to "15"),"nds.dark" to mapOf("radius" to "17")))
        val plain=ResolvedTheme(spec,false,ThemeWindow(320,640,false,"gba"))
        check(plain.radius==0 && plain.wallpaper==null && plain.key==Color(0xff6ce6b5))
        check(ResolvedTheme(spec,true,ThemeWindow(960,540,true,"nds")).radius==17)
    }
}
