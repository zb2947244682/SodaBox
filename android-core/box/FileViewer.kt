package com.jdjy.litebox

import android.graphics.BitmapFactory
import android.media.ExifInterface
import android.media.MediaExtractor
import android.media.MediaFormat
import android.media.MediaMetadataRetriever
import android.net.Uri
import android.webkit.*
import android.widget.Toast
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.*
import androidx.compose.foundation.gestures.rememberTransformableState
import androidx.compose.foundation.gestures.transformable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.*
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.*
import androidx.compose.ui.viewinterop.AndroidView
import androidx.compose.ui.window.Dialog
import androidx.media3.common.MediaItem
import androidx.media3.exoplayer.ExoPlayer
import androidx.media3.ui.PlayerView
import androidx.lifecycle.compose.LifecycleResumeEffect
import kotlinx.coroutines.*
import java.io.File
import java.util.Locale

internal data class Viewed(val name: String, val uri: Uri, val mime: String, val local: File? = null) {
    val media get() = mime.substringBefore('/') in setOf("audio", "video", "image")
    val html get() = isHtml(name, mime)
}

internal fun File.viewed() = Viewed(name, Uri.fromFile(this),
    MimeTypeMap.getSingleton().getMimeTypeFromExtension(extension.lowercase()).orEmpty(), this)

private fun mediaDuration(ms: Long) = String.format(Locale.ROOT, "%d:%02d:%02d", ms / 3600000, ms / 60000 % 60, ms / 1000 % 60)

internal fun FilesActivity.metadata(item: Viewed): String = buildString {
    fun field(key: String, value: String?, unit: String = "") {
        if (!value.isNullOrBlank()) appendLine("$key  $value$unit")
    }
    field("类型", item.mime)
    if (item.mime.startsWith("image/")) {
        runCatching {
            val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            openIncoming(item.uri).use { BitmapFactory.decodeStream(it, null, o) }
            if (o.outWidth > 0) field("尺寸", o.outWidth.toString() + " × " + o.outHeight, " px")
        }
        runCatching {
            val exif = openIncoming(item.uri).use { ExifInterface(it) }
            field("拍摄时间", exif.getAttribute(ExifInterface.TAG_DATETIME_ORIGINAL))
            field("相机", exif.getAttribute(ExifInterface.TAG_MODEL))
            field("光圈", exif.getAttribute(ExifInterface.TAG_F_NUMBER)?.let { "f/$it" })
            field("曝光", exif.getAttribute(ExifInterface.TAG_EXPOSURE_TIME), " 秒")
            field("感光度", exif.getAttribute(ExifInterface.TAG_ISO_SPEED_RATINGS))
        }
    } else if (item.media) {
        runCatching {
            MediaMetadataRetriever().use { r ->
                r.setDataSource(this@metadata, item.uri)
                fun get(key: Int) = r.extractMetadata(key)
                field("时长", get(MediaMetadataRetriever.METADATA_KEY_DURATION)?.toLongOrNull()?.let(::mediaDuration))
                field("码率", get(MediaMetadataRetriever.METADATA_KEY_BITRATE)?.toLongOrNull()?.let { (it / 1000).toString() }, " kbps")
                val width = get(MediaMetadataRetriever.METADATA_KEY_VIDEO_WIDTH)
                if (width != null) field("分辨率", width + " × " + get(MediaMetadataRetriever.METADATA_KEY_VIDEO_HEIGHT))
                field("旋转", get(MediaMetadataRetriever.METADATA_KEY_VIDEO_ROTATION), "°")
                field("标题", get(MediaMetadataRetriever.METADATA_KEY_TITLE))
                field("歌手", get(MediaMetadataRetriever.METADATA_KEY_ARTIST))
                field("专辑", get(MediaMetadataRetriever.METADATA_KEY_ALBUM))
                field("年份", get(MediaMetadataRetriever.METADATA_KEY_YEAR))
            }
        }
        val extractor = MediaExtractor()
        try {
            extractor.setDataSource(this@metadata, item.uri, null)
            for (i in 0 until extractor.trackCount) {
                val fmt = extractor.getTrackFormat(i)
                val type = fmt.getString(MediaFormat.KEY_MIME) ?: continue
                fun number(key: String) = if (fmt.containsKey(key)) fmt.getNumber(key).toString() else null
                if (type.startsWith("video/")) {
                    field("视频编码", type.substringAfter('/'))
                    field("帧率", number(MediaFormat.KEY_FRAME_RATE), " fps")
                } else if (type.startsWith("audio/")) {
                    field("音频编码", type.substringAfter('/'))
                    field("采样率", number(MediaFormat.KEY_SAMPLE_RATE), " Hz")
                    field("声道数", number(MediaFormat.KEY_CHANNEL_COUNT))
                }
            }
        } catch (_: Exception) {
            // Some containers expose tags but no readable track format.
        } finally { extractor.release() }
    }
}.trimEnd()

@Composable
private fun HtmlPage(value: String) {
    AndroidView(factory = { ctx ->
        WebView(ctx).apply {
            settings.apply {
                javaScriptEnabled = false
                allowFileAccess = false
                allowContentAccess = false
                blockNetworkLoads = true
            }
            webViewClient = object : WebViewClient() {
                override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest) = true
            }
            loadDataWithBaseURL(null, value, "text/html", "UTF-8", null)
        }
    }, modifier = Modifier.fillMaxSize(), onRelease = { it.destroy() })
}

@Composable
private fun FilesActivity.Media(item: Viewed, detailsModifier: Modifier) {
    if (item.mime.startsWith("image/")) {
        var zoom by remember { mutableFloatStateOf(1f) }
        var offset by remember { mutableStateOf(Offset.Zero) }
        val image by produceState<Result<android.graphics.Bitmap>?>(null, item) {
            value = withContext(Dispatchers.IO) {
                runCatching {
                    val source = android.graphics.ImageDecoder.createSource(contentResolver, item.uri)
                    android.graphics.ImageDecoder.decodeBitmap(source) { decoder, info, _ ->
                        val largest = maxOf(info.size.width, info.size.height)
                        if (largest > 3072) decoder.setTargetSampleSize((largest + 3071) / 3072)
                    }
                }
            }
        }
        val bitmap = image?.getOrNull()
        if (bitmap == null) Label(if (image == null) "读取中…" else "无法解码图片") else {
            Box(Modifier.fillMaxSize().clipToBounds().transformable(rememberTransformableState { factor, pan, _ ->
                zoom = (zoom * factor).coerceIn(1f, 8f)
                offset = if (zoom == 1f) Offset.Zero else offset + pan
            })) {
                Image(bitmap.asImageBitmap(), item.name, Modifier.fillMaxSize().graphicsLayer {
                    scaleX = zoom; scaleY = zoom; translationX = offset.x; translationY = offset.y
                })
            }
        }
    } else {
        val player = remember(item) { ExoPlayer.Builder(this).build() }
        var error by remember { mutableStateOf(false) }
        DisposableEffect(player) {
            player.addListener(object : androidx.media3.common.Player.Listener {
                override fun onPlayerError(e: androidx.media3.common.PlaybackException) { error = true }
            })
            player.setMediaItem(MediaItem.fromUri(item.uri))
            player.prepare()
            player.playWhenReady = true
            onDispose { player.release() }
        }
        LifecycleResumeEffect(player) { onPauseOrDispose { player.pause() } }
        if (error) Label("无法播放此文件，可尝试其他应用")
        else {
            if (item.mime.startsWith("audio/")) {
                val details by produceState("", item) {
                    value = withContext(Dispatchers.IO) { metadata(item) }
                }
                Column(detailsModifier.fillMaxWidth().background(panel, RoundedCornerShape(18.dp))
                    .verticalScroll(rememberScrollState()).padding(20.dp),
                    horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Label("♫", 42, accent, true)
                    Label(item.name, 18, ink, true, literal = true)
                    Label(details, 14, sub, literal = true)
                }
            }
            AndroidView(factory = { ctx ->
            PlayerView(ctx).apply {
                this.player = player
                if (item.mime.startsWith("audio/")) controllerShowTimeoutMs = 0
            }
            }, modifier = if (item.mime.startsWith("audio/")) Modifier.fillMaxWidth().height(222.dp)
                else Modifier.fillMaxSize(), onRelease = { it.player = null })
        }
    }
}

@Composable
internal fun FilesActivity.Viewer(item: Viewed, dir: File, ops: FileOps, close: () -> Unit) {
    val scope = rememberCoroutineScope()
    var doc by remember { mutableStateOf<TextDocument?>(null) }
    var value by remember { mutableStateOf("") }
    var error by remember { mutableStateOf("") }
    var saving by remember { mutableStateOf(false) }
    var preview by remember { mutableStateOf(item.html) }
    var dialog by remember { mutableStateOf("") }
    var newName by remember { mutableStateOf(item.name) }
    val dirty = doc?.let { it.text != value } == true
    fun leave() {
        if (!saving) {
            if (dirty) dialog = "放弃修改" else close()
        }
    }
    BackHandler { leave() }
    LaunchedEffect(item) {
        if (!item.media) {
            try {
                val loaded = withContext(Dispatchers.IO) { TextDocument(openIncoming(item.uri)) }
                value = loaded.text
                doc = loaded
            } catch (e: Exception) { error = e.message ?: "无法读取文本" }
        }
    }
    fun save(copy: Boolean) {
        val loaded = doc ?: return
        if (saving) return
        saving = true
        val content = value
        val name = newName
        scope.launch {
            try {
                withContext(Dispatchers.IO) {
                    if (copy) ops.importFile(dir, name) { loaded.encode(content).inputStream() }
                    else loaded.save(ops.checkPath(item.local!!), content)
                }
                Toast.makeText(this@Viewer, "已保存", Toast.LENGTH_SHORT).show()
                close()
            } catch (e: Exception) {
                dialog = ""
                Toast.makeText(this@Viewer, e.message ?: "保存失败，原文件已保留", Toast.LENGTH_LONG).show()
            } finally { saving = false }
        }
    }
    ToolHeader(item.name, ::leave) {
        if (item.media) Chip("属性") { dialog = "属性" }
        if (item.html) Chip(if (preview) "源码" else "预览", true) { preview = !preview }
    }
    Column(Modifier.fillMaxSize().padding(12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        if (item.media) Media(item, Modifier.weight(1f))
        else if (doc == null) Label(error.ifBlank { "读取中…" })
        else {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Label(doc!!.encoding.name() + if (dirty) " · 已修改" else "", 12, sub, m = Modifier.weight(1f))
                Chip("另存为") { dialog = "另存为" }
                if (item.local != null) Chip(if (saving) "保存中" else "保存", true, dirty && !saving) { save(false) }
            }
            if (preview) HtmlPage(value)
            else BasicTextField(value, { value = it }, Modifier.fillMaxSize().background(panel, RoundedCornerShape(14.dp))
                .padding(14.dp), enabled = !saving, textStyle = TextStyle(color = ink, fontSize = 15.sp,
                    lineHeight = 22.sp, fontFamily = FontFamily.Monospace), cursorBrush = SolidColor(accent))
        }
    }
    if (dialog.isNotEmpty()) Dialog({ dialog = "" }) {
        Column(Modifier.verticalScroll(rememberScrollState())) {
            CardBox {
                Label(dialog, 18, ink, true)
                when (dialog) {
                    "放弃修改" -> {
                        Label("尚未保存，确定退出吗？")
                        Action("不保存并退出", click = close)
                    }
                    "属性" -> {
                        val data by produceState("读取中…", item) {
                            this.value = withContext(Dispatchers.IO) {
                                val f = item.local
                                val basic = if (f == null) "" else f.path + "\n" + f.length() + " 字节\n" +
                                    java.text.DateFormat.getDateTimeInstance().format(java.util.Date(f.lastModified())) + "\n"
                                basic + metadata(item)
                            }
                        }
                        Label(item.name, 14, accent, literal = true)
                        Label(data, 14, ink, literal = true)
                    }
                    else -> {
                        Label(dir.path, 13, sub, literal = true)
                        BasicTextField(newName, { newName = it }, Modifier.fillMaxWidth().background(Color(0xff0b1220))
                            .padding(12.dp), singleLine = true, textStyle = TextStyle(color = ink, fontSize = 16.sp),
                            cursorBrush = SolidColor(accent))
                        Action("保存副本", true) { save(true) }
                    }
                }
                Chip("关闭") { dialog = "" }
            }
        }
    }
}
