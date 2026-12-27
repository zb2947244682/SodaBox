package com.jdjy.rapidgba

import com.jdjy.theme.*

import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.jdjy.feedback.EmulatorApp

internal val LocalIdentity=staticCompositionLocalOf<ArcadeIdentity> { error("ConsoleTheme required") }

internal class ArcadeIdentity(private val app:EmulatorApp, skinName:String?=null, language:String?=null) {
    private val prefs=app.getSharedPreferences("library",0)
    val themes=ThemeCatalog.all(app)
    var skin by mutableStateOf(ThemeCatalog.find(themes,skinName ?: prefs.getString("skin",null)))
        private set
    var tag by mutableStateOf(language ?: app.languageTag)
        private set

    fun preview(next:ThemeSpec) { skin=next }

    fun select(next:ThemeSpec) {
        prefs.edit().putString("skin",next.id).apply()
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
        var choosing by remember { mutableStateOf(false) }
        TvButton(mintText("皮肤")+" · "+mintText(identity.skin.title)) { choosing=true }
        if(choosing) ConsoleDialog({choosing=false}) {
            ConsolePanel {
                Label("皮肤",18,ink,true)
                identity.themes.forEach { option ->
                    val active=option.id==identity.skin.id
                    TvButton((if(active) "✓  " else "")+mintText(option.title),active) {
                        identity.select(option)
                        choosing=false
                    }
                }
                TvButton("返回") { choosing=false }
            }
        }
        TvButton(mintText("语言")+" · "+mintText(languages[current].second)) {
            identity.language(languages[(current+1)%languages.size].first)
        }
    } else {
        var open by remember { mutableStateOf(false) }
        MintButton("皮肤与语言",Modifier.fillMaxWidth()){ open=true }
        val original=remember(open){ identity.skin }
        val previousLanguage=remember(open){ identity.tag }
        fun cancel() {
            identity.preview(original)
            if(identity.tag!=previousLanguage) identity.language(previousLanguage)
            open=false
        }
        if(open) ConsoleDialog(::cancel) {
            ConsolePanel {
                Label("皮肤",18,ink,true)
                identity.themes.forEach { option ->
                    MintButton(option.title,Modifier.fillMaxWidth(),if(option==identity.skin) "star" else null,
                        if(option==identity.skin) mint else panel) { identity.preview(option) }
                }
                Label("语言",18,ink,true)
                languages.chunked(2).forEach { pair ->
                    Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                        pair.forEach { (tag,name) -> MenuTile(name,identity.tag==tag) { identity.language(tag) } }
                    }
                }
                MenuRow {
                    MenuTile("取消",false,::cancel)
                    MenuTile("完成",true){identity.select(identity.skin);open=false}
                }
            }
        }
    }
}
