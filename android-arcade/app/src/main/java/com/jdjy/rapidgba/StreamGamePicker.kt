package com.jdjy.rapidgba

import android.content.Context
import android.net.Uri
import android.widget.Toast
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.jdjy.arcade.*
import com.jdjy.stream.STREAM_CODE
import kotlinx.coroutines.*

internal data class StreamGame(val platform: Platform, val folder: Uri, val game: GameFile, val title: String) {
    fun playerIntent(context: Context, code: String) = (platform as? LocalPlatform)
        ?.launch(context, folder, game)?.putExtra("stream", true)?.putExtra(STREAM_CODE, code)
}

internal suspend fun Context.streamGames(platform: Platform): List<StreamGame> {
    val folder = shelf(platform.id).getString("tree", null)?.let(Uri::parse) ?: return emptyList()
    if (platform.unavailable() != null) return emptyList()
    val files = if (platform is LocalPlatform) {
        if (CorePlugin.installed(this, platform.id) == null) return emptyList()
        platform.scan(this, folder)
    } else {
        scanFolder(contentResolver, folder).filter { it.bytes == -1L || supportedRomSize(it.bytes) }
            .map { GameFile(it.uri, it.name, it.bytes) }
    }
    val aliases = getSharedPreferences("displayNames", 0)
    return files.map { file ->
        val title = aliases.getString(file.uri.toString(), null) ?: file.name.substringBeforeLast('.')
        StreamGame(platform, folder, file, title)
    }
}

@Composable
internal fun StreamGamePicker(home: HomeActivity, code: String, close: () -> Unit, gba: (Uri, String) -> Unit) {
    var games by remember { mutableStateOf(emptyList<StreamGame>()) }
    var loading by remember { mutableStateOf(true) }
    var query by remember { mutableStateOf("") }
    val launchError = mintText("无法打开游戏，请检查核心和游戏目录")
    var opening by remember { mutableStateOf(false) }
    LaunchedEffect(Unit) {
        coroutineScope {
            for (platform in platforms) launch {
                try {
                    val available = withContext(Dispatchers.IO) { home.streamGames(platform) }
                    if (available.isNotEmpty()) games = (games + available).sortedBy { it.title }
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Exception) {
                    // A revoked folder grant must not hide games from the other platforms.
                }
            }
        }
        loading = false
    }
    val visible = remember(games, query) {
        games.filter { "${it.platform.id} ${it.title} ${it.game.name}".contains(query.trim(), true) }
    }
    ConsoleDialog(close, scrollContent = false) {
        ConsolePanel {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Label("选择串流游戏", 19, ink, true, Modifier.weight(1f))
                MintButton("取消", action = close)
            }
            ShelfSearch(query) { query = it }
            if (visible.isEmpty()) Label(when {
                loading -> "正在读取本地游戏…"
                games.isEmpty() -> "没有可串流的游戏。请检查游戏目录、核心和访问权限，导入游戏后重新扫码。"
                else -> "未找到匹配的游戏，试试平台名称或文件名。"
            }, 14, sub)
            LazyColumn(Modifier.weight(1f, fill = false), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                items(visible, key = { it.platform.id + ":" + it.game.uri }) { entry ->
                    val platform = entry.platform
                    Row(Modifier.fillMaxWidth().mintClick(panel) {
                        if (!opening) {
                            opening = true
                            try {
                                val intent = entry.playerIntent(home, code)
                                if (intent != null) home.startActivity(intent) else gba(entry.game.uri, code)
                                close()
                            } catch (_: Exception) {
                                opening = false
                                Toast.makeText(home, launchError, Toast.LENGTH_LONG).show()
                            }
                        }
                    }.padding(12.dp), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        Label(platform.id.uppercase(), 14, accent, true, Modifier.width(48.dp), literal = true)
                        Label(entry.title, 15, ink, true, Modifier.weight(1f), literal = true)
                    }
                }
            }
        }
    }
}
