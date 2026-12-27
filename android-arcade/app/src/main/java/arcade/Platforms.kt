package com.jdjy.arcade

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.OpenableColumns
import kotlinx.coroutines.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.activity.compose.BackHandler
import androidx.compose.ui.platform.LocalContext
import com.jdjy.rapidgba.*
import com.jdjy.arcade.nds.NdsPlatform
import com.jdjy.arcade.gba.GbaPlatform
import androidx.compose.foundation.layout.*
import androidx.compose.ui.unit.dp
import androidx.compose.ui.Modifier

internal data class GameFile(val uri: Uri, val name: String, val bytes: Long)

internal interface Platform {
    val id: String
    val title: String
    val extensions: Set<String>
    fun unavailable(): String? = null
    @Composable fun Library(incoming: Uri?, consume: () -> Unit, exit: () -> Unit)
}

// New local systems supply their own media rules and runtime. The shelf never sees native handles.
internal interface LocalPlatform : Platform {
    val core: String
    val formats: String
    suspend fun scan(context: Context, folder: Uri): List<GameFile>
    suspend fun importFile(context: Context, folder: Uri, uri: Uri, confirm: suspend (String) -> Boolean): String
    fun launch(context: Context, folder: Uri, game: GameFile): Intent
    @Composable override fun Library(incoming: Uri?, consume: () -> Unit, exit: () -> Unit) {
        LocalShelf(this, incoming, consume)
    }
}

internal val platforms = listOf(GbaPlatform, NdsPlatform, PSP, PS2, NES, PSX, SFC, PS3)
internal fun folderInUse(context: Context, platform: String, folder: Uri): Boolean =
    platforms.any { other ->
        other.id != platform && context.shelf(other.id).getString("tree",null) == folder.toString()
    }

internal val LocalSelectPlatform = staticCompositionLocalOf<(Platform) -> Unit> { error("Missing arcade host") }

@Composable
internal fun Arcade(incoming: Uri?, consume: () -> Unit, exit: () -> Unit) {
    WithRoot { ArcadeContent(incoming,consume,exit) }
}

@Composable private fun ArcadeContent(incoming: Uri?, consume: () -> Unit, exit: () -> Unit) {
    val host = LocalContext.current as HomeActivity
    remember(host) { player(host) }
    val prefs = remember { host.getSharedPreferences("arcade", 0) }
    var id by rememberSaveable { mutableStateOf(prefs.getString("platform", null)) }
    val active = platforms.firstOrNull { it.id == id && it.unavailable() == null } ?: GbaPlatform
    fun select(platform: Platform) {
        if (platform.unavailable() != null) return
        id = platform.id
        prefs.edit().putString("platform", id).apply()
    }
    // Resolve the provider display name off the UI thread before handing a ROM to a core.
    var resolved by remember(incoming) { mutableStateOf(incoming == null) }
    var choices by remember(incoming) { mutableStateOf(emptyList<Platform>()) }
    LaunchedEffect(incoming) {
        if (incoming == null) return@LaunchedEffect
        if (host.gameInput == null) {
            val name = withContext(Dispatchers.IO) {
                runCatching {
                    host.contentResolver.query(incoming,arrayOf(OpenableColumns.DISPLAY_NAME),null,null,null)
                        ?.use { if(it.moveToFirst()) it.getString(0) else null }
                }.getOrNull() ?: incoming.lastPathSegment.orEmpty()
            }
            val ext = name.substringAfterLast('.',"").lowercase()
            val candidates = platforms.filter { ext in it.extensions }
            if(candidates.size>1) { choices=candidates; return@LaunchedEffect }
            val target = candidates.firstOrNull() ?: GbaPlatform
            val reason = target.unavailable()
            if(reason != null) {
                android.widget.Toast.makeText(host,reason,android.widget.Toast.LENGTH_LONG).show()
                consume()
            } else select(target)
        }
        resolved = true
    }
    LaunchedEffect(host.receiveShortcut) {
        if (host.receiveShortcut != null) select(GbaPlatform)
    }
    if (choices.isNotEmpty()) ConsoleDialog(consume) {
        ConsolePanel {
            Label("选择游戏所属平台",20,ink,true)
            for(p in choices) {
                val reason=p.unavailable()
                if(reason==null) MenuAction(p.title) { select(p); choices=emptyList(); resolved=true }
                else Label(reason)
            }
            MenuAction("取消",onClick=consume)
        }
    }
    if (!resolved && host.gameInput == null) return
    CompositionLocalProvider(LocalSelectPlatform provides ::select) {
        key(active.id) {
            val back = { if (active == GbaPlatform) exit() else { consume(); select(GbaPlatform) } }
            BackHandler(active != GbaPlatform) { back() }
            active.Library(incoming, consume, back)
        }
    }
}

@Composable
internal fun PlatformPicker(active: Platform, close: () -> Unit) {
    var manage by remember { mutableStateOf(false) }
    if(manage) { CoreManager { manage=false }; return }
    val select = LocalSelectPlatform.current
    val context = LocalContext.current
    val root = LocalRootPicker.current
    ConsoleDialog(close) {
        ConsolePanel {
            Row(verticalAlignment=androidx.compose.ui.Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) { Label("选择平台",20,ink,true) }
                MintButton("核心管理",fill=mint) { manage=true }
            }
            for (platform in platforms) {
                val reason = platform.unavailable()
                val installed = platform !is LocalPlatform || CorePlugin.installed(context,platform.id)!=null
                val title = platform.id.uppercase()+" · "+(if(platform==PS3) mintText("实验性") else platform.title)
                if (reason == null) {
                    val selected=platform==active
                    androidx.compose.foundation.layout.Row(
                        Modifier.fillMaxWidth().mintClick(if(selected) mint else panel) { close(); select(platform) }
                            .padding(horizontal=12.dp,vertical=9.dp),
                        verticalAlignment=androidx.compose.ui.Alignment.CenterVertically
                    ) {
                        androidx.compose.foundation.layout.Column(Modifier.weight(1f)) {
                            PixelText(platform.id.uppercase(),16,if(selected) deep else ink,strong=true)
                            PixelText(if(platform==PS3) "PlayStation 3 · "+mintText("实验性") else platform.title,13,if(selected) deep else sub)
                        }
                        PixelText(if(!installed) "未安装" else if(platform==GbaPlatform) "内置" else "已安装",
                            13,if(selected) deep else if(installed) accent else sub)
                    }
                } else {
                    Label(title,16,sub)
                    Label(reason,14,sub)
                }
            }
            MenuAction("游戏根目录") { close(); root() }
            MenuAction("返回",onClick=close)
        }
    }
}
