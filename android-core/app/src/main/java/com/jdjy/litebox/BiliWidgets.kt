package com.jdjy.litebox

import android.graphics.Bitmap
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.text.*
import androidx.compose.ui.unit.*
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.zui.compose.*

internal val rose = Color(0xffff9cbe)
private val cardShape = RoundedCornerShape(20.dp)
private val dark = Color(0xff291627)

@Composable
private fun VideoMark() {
    Canvas(Modifier.size(69.dp, 56.dp)) {
        val u = size.width / 68
        val pen = Stroke(3 * u, cap = StrokeCap.Round, join = StrokeJoin.Round)
        drawCircle(rose.copy(.08f), 31 * u)
        fun line(x: Int, y: Int, a: Int, b: Int) =
            drawLine(rose, Offset(x * u, y * u), Offset(a * u, b * u), 3 * u, StrokeCap.Round)
        line(26, 5, 33, 13)
        line(44, 5, 37, 13)
        drawRoundRect(rose, Offset(9 * u, 13 * u), Size(51 * u, 35 * u), CornerRadius(9 * u), pen)
        line(20, 49, 20, 51)
        line(49, 49, 49, 51)
        drawPath(
            Path().apply {
                moveTo(30 * u, 23 * u)
                lineTo(42 * u, 30 * u)
                lineTo(30 * u, 37 * u)
                close()
            },
            rose,
        )
        line(62, 6, 62, 12)
        line(59, 9, 65, 9)
    }
}

@Composable
internal fun SourceCard(
    input: String,
    enabled: Boolean,
    loading: Boolean,
    compact: Boolean,
    onEdit: (String) -> Unit,
    paste: () -> Unit,
    parse: () -> Unit,
) {
    val focus = LocalFocusManager.current
    Column(
        Modifier.fillMaxWidth()
            .background(
                Brush.linearGradient(
                    listOf(Color(0xff203453), Color(0xff252b49), Color(0xff3b2844))
                ),
                cardShape,
            )
            .border(1.dp, rose.copy(.15f), cardShape)
            .padding(15.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        if (!compact)
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(3.dp)) {
                    Label("视频链接", 20, ink, true)
                    Label("可直接粘贴 B 站的整段分享文案", 12, sub)
                }
                VideoMark()
            }
        ZuiInput(
            input,
            onEdit,
            Modifier.fillMaxWidth().background(Color(0x8810192b), RoundedCornerShape(14.dp)),
            placeholder = "链接、分享文案或 BV 号",
            enabled = enabled,
            trailing = {
                if (input.isNotEmpty() && enabled)
                    ZuiIcon(
                        Lucide.X,
                        "清空链接",
                        Modifier.clickable { onEdit("") }.padding(5.dp),
                        size = 18.dp,
                        tint = sub,
                    )
            },
        )
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            ZuiButton(
                {
                    focus.clearFocus()
                    paste()
                },
                Modifier.weight(1f),
                variant = ButtonVariant.Secondary,
                enabled = enabled,
            ) {
                ZuiIcon(Lucide.Copy, null, size = 17.dp)
                ZuiText("粘贴")
            }
            ZuiButton(
                {
                    focus.clearFocus()
                    parse()
                },
                Modifier.weight(1.28f),
                background = rose,
                foreground = dark,
                enabled = enabled && input.isNotBlank(),
                loading = loading,
            ) {
                if (!loading) ZuiIcon(Lucide.Search, null, size = 17.dp)
                ZuiText(if (loading) "解析中" else if (compact) "重新解析" else "解析")
            }
        }
    }
}

internal fun duration(seconds: Long): String {
    val minutes = seconds / 60
    return if (minutes >= 60) "%d:%02d:%02d".format(minutes / 60, minutes % 60, seconds % 60)
    else "%02d:%02d".format(minutes, seconds % 60)
}

internal fun Stream.estimate(quality: Int): String {
    val bandwidth = (videos.getOrNull(quality)?.bandwidth ?: 0L) + (audio?.bandwidth ?: 0L)
    val mb = bandwidth.toDouble() * seconds / 8388608.0
    return when {
        mb <= 0 -> "大小未知"
        mb >= 1024 -> "约 %.2f GB".format(mb / 1024)
        else -> "约 %.1f MB".format(mb)
    }
}

@Composable
internal fun VideoPreview(video: Video, cover: Bitmap?, part: Int, seconds: Long) {
    Column(Modifier.fillMaxWidth().clip(cardShape).background(panel)) {
        Box(
            Modifier.fillMaxWidth()
                .heightIn(max = 240.dp)
                .aspectRatio(16f / 9)
                .background(Color(0xff202e48)),
            contentAlignment = Alignment.Center,
        ) {
            if (cover != null)
                Image(
                    cover.asImageBitmap(),
                    "封面",
                    Modifier.fillMaxSize(),
                    contentScale = ContentScale.Crop,
                )
            else ZuiIcon(Lucide.Image, null, size = 38.dp, tint = sub)
            if (seconds > 0)
                Label(
                    duration(seconds),
                    12,
                    Color.White,
                    true,
                    Modifier.align(Alignment.BottomEnd)
                        .padding(10.dp)
                        .background(Color(0xbd070b15), RoundedCornerShape(6.dp))
                        .padding(horizontal = 7.dp, vertical = 2.dp),
                )
        }
        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Label(video.title, 16, ink, true)
            val current = video.parts[part]
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(7.dp),
            ) {
                if (video.author.isNotBlank()) {
                    ZuiIcon(Lucide.User, null, size = 15.dp, tint = rose)
                    ZuiText(
                        video.author,
                        Modifier.weight(1f),
                        style = TextStyle(fontSize = 13.sp),
                        color = rose,
                        maxLines = 1,
                    )
                }
                if (current.bv.isNotBlank()) Label(current.bv, 12, sub)
            }
        }
    }
}

@Composable
internal fun PartPicker(
    video: Video,
    part: Int,
    selected: Set<Int>,
    onSelect: (Set<Int>) -> Unit,
    onPreview: (Int) -> Unit,
    close: () -> Unit,
) {
    var query by remember { mutableStateOf("") }
    val matches =
        remember(video, query) {
            video.parts.indices.filter {
                video.parts[it].title.contains(query, true) || (it + 1).toString() == query.trim()
            }
        }
    val list =
        androidx.compose.foundation.lazy.rememberLazyListState(initialFirstVisibleItemIndex = part)
    Dialog(close, DialogProperties(usePlatformDefaultWidth = false)) {
        Column(
            Modifier.padding(12.dp)
                .widthIn(max = 580.dp)
                .fillMaxWidth()
                .fillMaxHeight(.88f)
                .background(Color(0xff101b2f), cardShape)
                .padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Label("选集 · " + video.parts.size, 18, ink, true, Modifier.weight(1f))
                ZuiButton(close, iconOnly = true, variant = ButtonVariant.Ghost) {
                    ZuiIcon(Lucide.X, "关闭选集")
                }
            }
            ZuiInput(
                query,
                { query = it.take(128) },
                Modifier.fillMaxWidth(),
                placeholder = "搜索标题或集数",
                leading = { ZuiIcon(Lucide.Search, null, tint = sub) },
            )
            LaunchedEffect(query) { if (query.isNotBlank()) list.scrollToItem(0) }
            Row(verticalAlignment = Alignment.CenterVertically) {
                ZuiButton(
                    { onSelect(selected + matches) },
                    variant = ButtonVariant.Ghost,
                    size = ZuiSize.Small,
                ) {
                    ZuiText("全选")
                }
                ZuiButton(
                    { onSelect((selected - matches.toSet()) + (matches - selected)) },
                    variant = ButtonVariant.Ghost,
                    size = ZuiSize.Small,
                ) {
                    ZuiText("反选")
                }
                ZuiButton(
                    { onSelect(emptySet()) },
                    variant = ButtonVariant.Ghost,
                    size = ZuiSize.Small,
                ) {
                    ZuiText("清空")
                }
            }
            if (matches.isEmpty()) Label("没有匹配的选集", 14, sub)
            LazyColumn(
                Modifier.weight(1f),
                state = list,
                verticalArrangement = Arrangement.spacedBy(4.dp),
            ) {
                items(matches.size, key = { matches[it] }) { pos ->
                    val i = matches[pos]
                    val checked = i in selected
                    Row(
                        Modifier.fillMaxWidth()
                            .background(
                                if (i == part) accent.copy(.12f) else panel,
                                RoundedCornerShape(12.dp),
                            ),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        ZuiCheckbox(checked, { onSelect(if (it) selected + i else selected - i) })
                        Label((i + 1).toString(), 13, if (i == part) rose else sub, true)
                        Label(
                            video.parts[i].title,
                            14,
                            if (i == part) rose else ink,
                            i == part,
                            Modifier.weight(1f)
                                .clickable {
                                    onPreview(i)
                                    close()
                                }
                                .padding(12.dp),
                        )
                    }
                }
            }
            Label("点标题预览，勾选后批量下载", 12, sub)
            ZuiButton(close, Modifier.fillMaxWidth(), background = rose, foreground = dark) {
                ZuiText(if (selected.isEmpty()) "仅下载当前集" else "完成 · 已选 " + selected.size + " 集")
            }
        }
    }
}

@Composable
internal fun QualityPanel(stream: Stream, quality: Int, enabled: Boolean, onSelect: (Int) -> Unit) {
    CardBox {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            ZuiIcon(Lucide.SlidersHorizontal, null, tint = rose, size = 18.dp)
            Label("下载规格", 16, ink, true, Modifier.weight(1f))
            Label("MP4", 12, sub, true)
        }
        ZuiWrap {
            val options =
                stream.videos.indices.toList() +
                    if (stream.audio != null) listOf(-1) else emptyList()
            for (i in options) {
                val active = i == quality
                val label =
                    stream.videos
                        .getOrNull(i)
                        ?.label
                        ?.replace("avc1", "H.264")
                        ?.replace("hev1", "H.265") ?: "仅音频"
                ZuiButton(
                    { onSelect(i) },
                    variant = ButtonVariant.Secondary,
                    size = ZuiSize.Small,
                    enabled = enabled,
                    background = if (active) rose.copy(.16f) else null,
                    foreground = if (active) rose else ink,
                ) {
                    if (active) ZuiIcon(Lucide.Check, null, size = 15.dp)
                    ZuiText(label)
                }
            }
        }
        Label(
            when {
                stream.audio == null -> "本集没有音轨，将保存为无声 MP4"
                quality < 0 -> "仅保留音轨，使用 MP4 封装"
                else -> "含音频  ·  " + (stream.audio.bandwidth / 1000) + " kbps"
            },
            13,
            sub,
        )
    }
}
