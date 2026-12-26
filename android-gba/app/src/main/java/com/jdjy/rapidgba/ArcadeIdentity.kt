package com.jdjy.rapidgba

import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.jdjy.feedback.EmulatorApp

internal val LocalIdentity=staticCompositionLocalOf<ArcadeIdentity> { error("ConsoleTheme required") }

internal class ArcadeIdentity(private val app:EmulatorApp, skinName:String?=null, language:String?=null) {
    private val prefs=app.getSharedPreferences("library",0)
    var skin by mutableStateOf(ArcadeSkin.entries.firstOrNull { it.name==(skinName ?: prefs.getString("skin",null)) } ?: ArcadeSkin.MINT)
        private set
    var tag by mutableStateOf(language ?: app.languageTag)
        private set

    fun select(next:ArcadeSkin) {
        prefs.edit().putString("skin",next.name).apply()
        skin=next
    }

    fun language(next:String) {
        app.selectLanguage(next)
        tag=next
    }
}

@Composable
internal fun IdentitySelector(tv:Boolean=false) {
    val identity=LocalIdentity.current
    val languages=listOf("" to "跟随系统","zh" to "简体中文","en" to "English","ja" to "日本語")
    val current=languages.indexOfFirst { it.first==identity.tag }.coerceAtLeast(0)
    if(tv) {
        TvButton(mintText("皮肤")+" · "+mintText(identity.skin.title)) {
            identity.select(ArcadeSkin.entries[(identity.skin.ordinal+1)%ArcadeSkin.entries.size])
        }
        TvButton(mintText("语言")+" · "+mintText(languages[current].second)) {
            identity.language(languages[(current+1)%languages.size].first)
        }
    } else {
        var open by remember { mutableStateOf(false) }
        MintButton("皮肤与语言",Modifier.fillMaxWidth()){ open=true }
        if(open) ConsoleDialog({open=false}) {
            ConsolePanel {
                Label("皮肤",18,ink,true)
                ArcadeSkin.entries.forEach { option ->
                    MintButton(option.title,Modifier.fillMaxWidth(),if(option==identity.skin) "star" else null,
                        if(option==identity.skin) mint else panel) { identity.select(option) }
                }
                Label("语言",18,ink,true)
                languages.chunked(2).forEach { pair ->
                    Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                        pair.forEach { (tag,name) -> MenuTile(name,identity.tag==tag) { identity.language(tag) } }
                    }
                }
                MenuAction("完成",true){open=false}
            }
        }
    }
}
