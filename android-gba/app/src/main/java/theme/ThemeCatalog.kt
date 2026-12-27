package com.jdjy.theme

import android.content.Context
import android.content.Intent
import androidx.compose.ui.graphics.Color
import org.json.JSONObject

internal data class ThemeSpec(
    val id:String, val title:String, val order:Int, val folder:String,
    val base:Map<String,String>, val variants:Map<String,Map<String,String>>
)

internal data class ThemeWindow(val width:Int,val height:Int,val tv:Boolean,val platform:String) {
    val device get() = when { tv -> "tv"; width>=600 -> "tablet"; else -> "phone" }
    val orientation get() = if (width>height) "landscape" else "portrait"
}

private fun JSONObject.valuesMap() = keys().asSequence().associateWith { getString(it) }

internal object ThemeCatalog {
    val fallback=ThemeSpec("MINT","薄荷牧场",0,"mint",emptyMap(),emptyMap())
    @Volatile private var loaded:List<ThemeSpec>?=null
    fun all(context:Context):List<ThemeSpec> = loaded ?: synchronized(this) {
        loaded ?: read(context).also { loaded=it }
    }
    private fun read(context:Context):List<ThemeSpec> {
        val assets=context.assets
        val entries=assets.list("themes").orEmpty().sorted().mapNotNull { folder ->
            runCatching {
                val doc=assets.open("themes/$folder/theme.json").bufferedReader().use { JSONObject(it.readText()) }
                require(doc.getInt("schema")==1)
                val id=doc.getString("id")
                require(id.matches(Regex("[A-Za-z0-9._-]{1,64}")))
                val variants=doc.optJSONObject("variants") ?: JSONObject()
                ThemeSpec(id,doc.getString("title"),doc.optInt("order",100),folder,
                    doc.getJSONObject("base").valuesMap(),
                    variants.keys().asSequence().associateWith { variants.getJSONObject(it).valuesMap() })
            }.getOrElse { android.util.Log.w("SodaTheme","Skipping $folder",it); null }
        }
        return (entries+fallback).distinctBy { it.id }.sortedBy { it.order }
    }
    fun find(themes:List<ThemeSpec>,id:String?)=themes.firstOrNull { it.id==id } ?: fallback
}

// Resolve once per configuration change. No JSON, asset decoding or preferences on the frame path.
internal class ResolvedTheme(val spec:ThemeSpec,val dark:Boolean,window:ThemeWindow) {
    private val tokens=buildMap {
        putAll(spec.base)
        val mode=if(dark) "dark" else "light"
        for (scope in listOf(mode,window.device,window.orientation,window.platform,
            window.device+"."+window.orientation,window.device+"."+mode,window.platform+"."+mode))
            spec.variants[scope]?.let { putAll(it) }
    }
    private fun number(key:String,default:Int,max:Int)=tokens[key]?.toIntOrNull()?.coerceIn(0,max) ?: default
    private fun color(key:String,default:Color):Color {
        val value=tokens[key] ?: return default
        return if(value.matches(Regex("#[0-9a-fA-F]{6}"))) Color(android.graphics.Color.parseColor(value)) else default
    }
    private val deep=Color(0xff18393a)
    val key=color("key",Color(0xff6ce6b5))
    val utility=color("utility",Color(0xffe4ebf1))
    val face=color("face",Color(0xffffce56))
    val turbo=color("turbo",Color(0xffff746a))
    val shell=color("shell",if(dark) Color(0xff235552) else Color(0xff9ee9bf))
    val canvas=color("canvas",if(dark) Color(0xff182734) else Color(0xffecf5db))
    val surface=color("surface",if(dark) Color(0xff263645) else Color(0xfffffef1))
    val raised=color("raised",if(dark) Color(0xff374b56) else Color(0xffdef3db))
    val selected=color("selected",if(dark) Color(0xff22554e) else Color(0xffbaefd5))
    val edge=color("edge",if(dark) Color(0xff0a1621) else deep)
    val text=color("text",if(dark) Color(0xfff6ffe9) else deep)
    val muted=color("muted",if(dark) Color(0xffb5cbd0) else Color(0xff47665d))
    val accent=color("accent",if(dark) key else Color(0xff11604a))
    val highlight=color("highlight",if(dark) Color(0xffffce56) else Color(0xff764209))
    val danger=color("danger",if(dark) Color(0xffffad9e) else Color(0xff9b302e))
    val positive=accent
    val primary=accent
    val onPrimary=color("onPrimary",if(dark) deep else Color.White)
    val frame=color("frame",deep)
    val trim=color("trim",key)
    val focus=color("focus",if(dark) Color(0xffffdf7f) else Color(0xff973700))
    val radius=number("radius",4,28)
    val stroke=number("stroke",2,4)
    val depth=number("depth",3,6)
    val ring=number("ring",if(window.tv) 4 else 3,6).coerceAtLeast(2)
    val outset=number("outset",6,16)
    val displayFont=tokens["displayFont"]
    val pixelFont=tokens["font"]!="system"
    val finish=tokens["finish"]?.takeIf { it in setOf("metal","prism") } ?: "flat"
    val pixel=finish=="flat"
    val artAliases=tokens.filterKeys { it.startsWith("icon.") }.mapKeys { it.key.removePrefix("icon.") }
    val artPath=if(tokens["art"]=="art") "themes/${spec.folder}/art" else null
    val wallpaper=tokens["wallpaper"]?.takeIf { it.matches(Regex("[a-z0-9_-]+\\.webp")) }
        ?.let { "themes/${spec.folder}/$it" }
    val opacity=number("opacity",if(dark) 16 else 12,65)/100f
    val anchor=number("anchor",50,100)/100f
    val card=listOf(surface,surface)
    val button=listOf(raised,raised)
    val action=listOf(primary,primary)
}

// Single launch snapshot for :nds, :disc and :screen. Resolve SYSTEM in the destination.
internal fun Intent.themeSnapshot(context:Context):Intent {
    val library=context.getSharedPreferences("library",0)
    return putExtra("skin",library.getString("skin","MINT"))
        .putExtra("appearance",library.getString("appearance","SYSTEM"))
        .putExtra("language",context.getSharedPreferences("appLanguage",0).getString("tag",""))
}
