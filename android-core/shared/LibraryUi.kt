package com.jdjy.litebox

import android.content.Intent
import android.net.Uri
import android.provider.DocumentsContract.Document
import androidx.compose.ui.semantics.Role
import androidx.compose.foundation.*
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.layout.layout
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.drawscope.*
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
internal data class Cartridge(val uri: Uri, val name: String, val bytes: Long)

internal val romColumns =
    arrayOf(
        Document.COLUMN_DOCUMENT_ID,
        Document.COLUMN_DISPLAY_NAME,
        Document.COLUMN_MIME_TYPE,
        Document.COLUMN_SIZE,
    )

@Composable
internal fun RowScope.GameAction(title: String, destructive: Boolean = false, click: () -> Unit) {
    val shape = RoundedCornerShape(12.dp)
    Box(Modifier.weight(1f).heightIn(min = 48.dp)
        .background(if (destructive) Color(0x52ae435d) else Color(0x9049437b), shape)
        .border(1.dp, if (destructive) Color(0x66ff909e) else Color(0x488c87ce), shape)
        .clickable(role = Role.Button, onClick = click).padding(8.dp),
        contentAlignment = Alignment.Center) {
        Label(title, 14, if (destructive) Color(0xffffb4ab) else ink, true)
    }
}

@Composable
internal fun SettingRow(title: String, description: String, checked: Boolean? = null, onClick: () -> Unit) {
    val shape = RoundedCornerShape(14.dp)
    Row(
        Modifier.fillMaxWidth()
            .background(Color(0x6049437b), shape)
            .border(1.dp, Color(0x488c87ce), shape)
            .then(if (checked == null) Modifier.clickable(role = Role.Button, onClick = onClick)
                else Modifier.toggleable(checked, role = Role.Switch) { onClick() })
            .padding(horizontal = 14.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(3.dp)) {
            Label(title, 16, ink, true)
            androidx.compose.foundation.text.BasicText(
                com.jdjy.feedback.uiText(description),
                style = androidx.compose.ui.text.TextStyle(
                    color = sub,
                    fontSize = 13.sp,
                    lineHeight = 20.sp,
                ),
                maxLines = 1,
                overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
            )
        }
        if (checked == null) Label("›", 23, Color(0xffffdf94), true)
        else Box(Modifier.size(44.dp, 26.dp)
            .background(if (checked) accent else Color(0xff646176), RoundedCornerShape(13.dp))
            .padding(3.dp), contentAlignment = if (checked) Alignment.CenterEnd else Alignment.CenterStart) {
            Box(Modifier.size(20.dp).background(if (checked) Color(0xff171525) else ink, RoundedCornerShape(10.dp)))
        }
    }
}

@Composable
internal fun ControllerGlyph() {
    val tint = Color(0xffb09aff)
    Canvas(Modifier.size(52.dp).background(tint.copy(.13f), RoundedCornerShape(16.dp)).padding(10.dp)) {
        scale(size.width / 32, pivot = Offset.Zero) {
            drawRoundRect(tint, Offset(2f, 7f), Size(28f, 18f), CornerRadius(7f), Stroke(2.3f))
            drawLine(tint, Offset(6f, 16f), Offset(12f, 16f), 2.4f, StrokeCap.Round)
            drawLine(tint, Offset(9f, 13f), Offset(9f, 19f), 2.4f, StrokeCap.Round)
            drawCircle(tint, 1.8f, Offset(21f, 18f))
            drawCircle(tint, 1.8f, Offset(25f, 14f))
        }
    }
}

@Composable
internal fun RecordingBrowser(
    game: Cartridge, movies: List<Cartridge>, close: () -> Unit, delete: (Cartridge) -> Unit,
) {
    val ctx = LocalContext.current
    var selected by remember(game) { mutableStateOf<Cartridge?>(null) }
    var confirming by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf("") }
    val movie = selected
    fun back() {
        error = ""
        when {
            confirming -> confirming = false
            selected != null -> selected = null
            else -> close()
        }
    }
    ConsoleDialog(onDismissRequest = { back() }, scrollContent = movie != null) {
        ConsolePanel {
            if (movie == null) {
                Label("录像列表 · " + game.name.dropLast(4), 17, ink, true)
                if (movies.isEmpty()) Label("该游戏暂无录像。", 14, sub)
                LazyColumn(Modifier.weight(1f, fill = false), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    items(movies, key = { it.uri.toString() }) { item ->
                        SettingRow(item.name.removePrefix(game.name.dropLast(4) + "-"),
                            android.text.format.Formatter.formatFileSize(ctx, item.bytes)) { selected = item }
                    }
                }
                MenuAction("关闭", true, close)
            } else {
                Label(movie.name, 16, ink, true)
                if (confirming) {
                    Label("确认删除这条录像及其录制起点文件？此操作无法撤销。", 14, sub)
                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        GameAction("取消") { back() }
                        GameAction("确认删除", true) { delete(movie) }
                    }
                } else {
                    if (error.isNotEmpty()) Label(error, 14, Color(0xffffb4ab))
                    MenuAction("播放", true) {
                        error = ""
                        ctx.startActivity(Intent(ctx, RecordingPlayerActivity::class.java).setData(movie.uri))
                    }
                    MenuAction("分享") {
                        runCatching { ctx.startActivity(shareFile(movie.uri, movie.name, "video/mp4", "分享录像")) }
                            .onFailure { error = "无法打开系统分享，请检查文件和权限。" }
                    }
                    Row { GameAction("删除", true) { confirming = true } }
                    MenuAction("返回录像列表") { back() }
                }
            }
        }
    }
}
