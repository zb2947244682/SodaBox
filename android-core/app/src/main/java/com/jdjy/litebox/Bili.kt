package com.jdjy.litebox

import android.content.Intent
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.media.*
import android.net.Uri
import android.provider.DocumentsContract
import android.webkit.CookieManager
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.CreateDocument
import androidx.activity.result.contract.ActivityResultContracts.OpenDocumentTree
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.zui.compose.*
import java.io.*
import java.net.*
import java.nio.ByteBuffer
import java.security.MessageDigest
import kotlinx.coroutines.*
import org.json.*

private const val api = "https://api.bilibili.com"
private const val site = "https://www.bilibili.com/"

private class SiteError(val reason: String) : Exception(reason)

private fun connect(link: String, redirect: Boolean = true): HttpURLConnection {
    var url = URL(link.replaceFirst("http://", "https://"))
    repeat(5) {
        val host = url.host.lowercase()
        require(
            url.protocol == "https" &&
                url.userInfo == null &&
                (host in shortHosts ||
                    host.endsWith(".bilibili.com") ||
                    host.endsWith(".hdslb.com") ||
                    host.endsWith(".bilivideo.com") ||
                    host.endsWith(".bilivideo.cn") ||
                    host.endsWith(".akamaized.net") ||
                    host.endsWith(".edge.mountaintoys.cn"))
        )
        val c = url.openConnection() as HttpURLConnection
        c.instanceFollowRedirects = false
        c.useCaches = false
        c.connectTimeout = 12000
        c.readTimeout = 20000
        c.setRequestProperty(
            "User-Agent",
            "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36",
        )
        c.setRequestProperty(
            "Referer",
            if (url.path.startsWith("/x/space/")) "https://space.bilibili.com/" else site,
        )
        if (host == "api.bilibili.com" || host == "passport.bilibili.com")
            CookieManager.getInstance().getCookie(url.toString())?.let {
                c.setRequestProperty("Cookie", it)
            }
        val code = c.responseCode
        if (code in 300..399 && redirect) {
            val loc = c.getHeaderField("Location")
            c.disconnect()
            url = URL(url, loc)
        } else {
            if (code !in 200..399) {
                c.disconnect()
                throw SiteError(
                    if (code == 412) "平台暂时限制访问，请登录或稍后重试（HTTP 412）" else "请求失败 HTTP " + code
                )
            }
            return c
        }
    }
    error("redirect")
}

internal fun json(url: String): JSONObject {
    val c = connect(url)
    return try {
        if (c.url.host == "passport.bilibili.com" || c.url.host == "api.bilibili.com") {
            val manager = CookieManager.getInstance()
            for ((k, values) in c.headerFields) if (k.equals("Set-Cookie", true))
                values.forEach { manager.setCookie(c.url.toString(), it) }
            manager.flush()
        }
        val root = JSONObject(c.inputStream.limited(8 * 1024 * 1024).decodeToString())
        if (root.optInt("code") != 0 && !url.endsWith("/nav"))
            throw SiteError(root.optString("message", "解析失败").take(100))
        root.optJSONObject("data") ?: root.getJSONObject("result")
    } finally {
        c.disconnect()
    }
}

private fun JSONArray?.items() =
    if (this == null) emptyList() else List(length()) { getJSONObject(it) }

internal data class Part(
    val bv: String,
    val cid: Long,
    val title: String,
    val ep: Long = 0,
    val cover: String = "",
)

internal data class Video(
    val title: String,
    val cover: String,
    val parts: List<Part>,
    val index: Int,
    val pages: Int = 1,
    val author: String = "",
)

private fun signedQuery(query: String): String {
    val img = json(api + "/x/web-interface/nav").getJSONObject("wbi_img")
    fun key(k: String) = img.getString(k).substringAfterLast('/').substringBefore('.')
    val keys = key("img_url") + key("sub_url")
    val order =
        intArrayOf(
            46,
            47,
            18,
            2,
            53,
            8,
            23,
            32,
            15,
            50,
            10,
            31,
            58,
            3,
            45,
            35,
            27,
            43,
            5,
            49,
            33,
            9,
            42,
            19,
            29,
            28,
            14,
            39,
            12,
            38,
            41,
            13,
        )
    val params = query + "&wts=" + System.currentTimeMillis() / 1000
    val digest =
        MessageDigest.getInstance("MD5")
            .digest((params + order.joinToString("") { keys[it].toString() }).toByteArray())
    return params + "&w_rid=" + digest.joinToString("") { "%02x".format(it) }
}

private val shortHosts = setOf("b23.tv", "bili2233.cn")
private val videoHosts =
    setOf("www.bilibili.com", "bilibili.com", "m.bilibili.com", "space.bilibili.com")
private val separators = Regex("[\\s\\u00a0\\u3000【】（）「」《》<>\\[\\]()\"'，。！？；：、]+")

internal fun shareTarget(input: String): String {
    require(input.length <= 16384)
    for (token in separators.splitToSequence(input)) {
        val link =
            token
                .replace("\\://", "://")
                .removePrefix("https://")
                .removePrefix("http://")
                .removePrefix("//")
        val host = link.substringBefore('/', "")
        if (host in shortHosts || host in videoHosts)
            return "https://" + link.trimEnd('.', ',', ';', '!')
    }
    return input.trim()
}

internal fun expandShare(input: String, location: (String) -> String): String {
    var target = shareTarget(input)
    if (!target.startsWith("https://")) return target
    repeat(5) { hop ->
        val uri = Uri.parse(target)
        if (
            uri.scheme !in setOf("http", "https") ||
                uri.encodedAuthority !in shortHosts + videoHosts
        )
            throw SiteError("短链跳转到了不支持的地址")
        if (uri.host in videoHosts) return target
        val code = uri.pathSegments.firstOrNull()
        if (code == null || !code.matches(Regex("[A-Za-z0-9_-]{1,128}"))) throw SiteError("短链格式不正确")
        if (hop == 4) throw SiteError("短链跳转次数过多")
        val next = location("https://" + uri.host + "/" + code)
        target = if (next.startsWith("//")) "https:$next" else next
    }
    throw SiteError("短链解析失败")
}

internal fun parseVideo(input: String, page: Int = 1): Video {
    val s =
        expandShare(input) { link ->
            val c = connect(link, false)
            try {
                c.getHeaderField("Location") ?: throw SiteError("短链已失效或无法跳转")
            } finally {
                c.disconnect()
            }
        }
    Regex("space[.]bilibili[.]com/([0-9]+)").find(s)?.let { match ->
        val query = "mid=" + match.groupValues[1] + "&order=pubdate&pn=" + page + "&ps=30"
        val data = json(api + "/x/space/wbi/arc/search?" + signedQuery(query))
        val count = data.getJSONObject("page").getInt("count")
        val rows = data.getJSONObject("list").getJSONArray("vlist").items()
        if (rows.isEmpty()) throw SiteError("本页没有公开投稿")
        return Video(
            "UP 主投稿 · " + count + " 条",
            rows.first().optString("pic"),
            rows.map {
                Part(it.getString("bvid"), 0, it.getString("title"), cover = it.optString("pic"))
            },
            0,
            (count + 29) / 30,
        )
    }
    val season = Regex("(?:/play/|^)(ss|ep)([0-9]+)").find(s)
    if (season != null) {
        val id = season.groupValues[2].toLong()
        val ep = season.groupValues[1] == "ep"
        val info = json(api + "/pgc/view/web/season?" + (if (ep) "ep_id=" else "season_id=") + id)
        val parts =
            info.getJSONArray("episodes").items().map {
                Part(
                    it.optString("bvid"),
                    it.getLong("cid"),
                    it.optString("title") + " " + it.optString("long_title"),
                    it.getLong("id"),
                    it.optString("cover"),
                )
            }
        require(parts.isNotEmpty())
        return Video(
            info.getString("title"),
            info.getString("cover"),
            parts,
            if (ep) parts.indexOfFirst { it.ep == id }.coerceAtLeast(0) else 0,
        )
    }
    val id =
        Regex("BV[A-Za-z0-9]{10}|av[0-9]+", RegexOption.IGNORE_CASE).find(s)?.value
            ?: throw SiteError("请输入视频链接、BV 号或番剧链接")
    val view =
        json(
            api +
                "/x/web-interface/view?" +
                if (id.startsWith("av", true)) "aid=" + id.drop(2) else "bvid=BV" + id.drop(2)
        )
    val bv = view.getString("bvid")
    val pages = view.getJSONArray("pages").items()
    val seasonParts =
        view
            .optJSONObject("ugc_season")
            ?.optJSONArray("sections")
            .items()
            .flatMap { it.optJSONArray("episodes").items() }
            .filter { it.has("bvid") && it.has("cid") }
    val parts =
        if (pages.size == 1 && seasonParts.any { it.optString("bvid") == bv })
            seasonParts.map {
                Part(
                    it.getString("bvid"),
                    it.getLong("cid"),
                    it.optString("title"),
                    cover = it.optJSONObject("arc")?.optString("pic").orEmpty(),
                )
            }
        else pages.map { Part(bv, it.getLong("cid"), it.optString("part")) }
    val p = Uri.parse(s).getQueryParameter("p")?.toIntOrNull() ?: 1
    val idx = if (pages.size == 1) parts.indexOfFirst { it.bv == bv } else p - 1
    require(idx in parts.indices)
    return Video(
        view.getString("title"),
        view.getString("pic"),
        parts,
        idx,
        author = view.optJSONObject("owner")?.optString("name").orEmpty(),
    )
}

internal data class Track(val urls: List<String>, val bandwidth: Long, val label: String)

internal data class Stream(val videos: List<Track>, val audio: Track?, val seconds: Long)

internal fun streams(p: Part): Stream {
    if (p.cid == 0L)
        return streams(
            p.copy(cid = json(api + "/x/web-interface/view?bvid=" + p.bv).getLong("cid"))
        )
    val params = "cid=" + p.cid + "&fnval=4048&fnver=0&fourk=1&from_client=BROWSER&qn=127"
    val data =
        if (p.ep != 0L) json(api + "/pgc/player/web/playurl?ep_id=" + p.ep + "&" + params)
        else json(api + "/x/player/playurl?bvid=" + p.bv + "&" + params)
    val dash =
        data.optJSONObject("dash")
            ?: data.optJSONObject("video_info")?.optJSONObject("dash")
            ?: throw SiteError("该视频暂不可用，请检查登录和观看权限")
    fun tracks(kind: String) =
        dash.optJSONArray(kind).items().mapNotNull { t ->
            val url = t.optString("baseUrl", t.optString("base_url"))
            if (url.isBlank()) return@mapNotNull null
            val urls = mutableListOf(url)
            (t.optJSONArray("backupUrl") ?: t.optJSONArray("backup_url"))?.let { a ->
                repeat(a.length()) { urls += a.getString(it) }
            }
            Track(
                urls,
                t.optLong("bandwidth"),
                t.optString("height") + "p · " + t.optString("codecs").substringBefore("."),
            )
        }
    val video =
        tracks("video")
            .filter { it.label.contains("avc", true) || it.label.contains("hev", true) }
            .distinctBy { it.label }
    val audio = tracks("audio").maxByOrNull { it.bandwidth }
    if (video.isEmpty() && audio == null) throw SiteError("没有可下载的音视频轨道")
    return Stream(video, audio, dash.optLong("duration"))
}

internal suspend fun fetch(track: Track, file: File, progress: (Long, Long) -> Unit) {
    for (url in track.urls) {
        currentCoroutineContext().ensureActive()
        try {
            val c = connect(url)
            try {
                val length = c.contentLengthLong
                var done = 0L
                c.inputStream.use { input ->
                    file.outputStream().use { out ->
                        val buf = ByteArray(131072)
                        while (true) {
                            currentCoroutineContext().ensureActive()
                            val n = input.read(buf)
                            if (n < 0) break
                            out.write(buf, 0, n)
                            done += n
                            progress(done, length)
                        }
                    }
                }
                if (done > 0 && (length < 0 || done == length)) return
            } finally {
                c.disconnect()
            }
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {}
    }
    throw SiteError("下载失败，请重新解析或检查可用空间")
}

internal suspend fun mux(files: List<File>, output: File) {
    val mux = MediaMuxer(output.path, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
    val sources = mutableListOf<MediaExtractor>()
    try {
        files.forEach { f ->
            val ex = MediaExtractor()
            sources += ex
            ex.setDataSource(f.path)
            ex.selectTrack(0)
            mux.addTrack(ex.getTrackFormat(0))
        }
        mux.start()
        val buf = ByteBuffer.allocateDirect(8 * 1024 * 1024)
        val info = MediaCodec.BufferInfo()
        while (true) {
            currentCoroutineContext().ensureActive()
            val i =
                sources.indices
                    .filter { sources[it].sampleTrackIndex >= 0 }
                    .minByOrNull { sources[it].sampleTime } ?: break
            val ex = sources[i]
            buf.clear()
            val n = ex.readSampleData(buf, 0)
            require(n >= 0)
            info.set(
                0,
                n,
                ex.sampleTime,
                if (ex.sampleFlags and MediaExtractor.SAMPLE_FLAG_SYNC != 0)
                    MediaCodec.BUFFER_FLAG_KEY_FRAME
                else 0,
            )
            mux.writeSampleData(i, buf, info)
            ex.advance()
        }
        mux.stop()
    } finally {
        sources.forEach { it.release() }
        mux.release()
    }
}

private suspend fun muxAndCopy(
    files: List<File>,
    out: File,
    dest: Uri?,
    tree: Uri?,
    name: String,
    resolver: android.content.ContentResolver,
    created: (Uri) -> Unit,
) {
    var pending: Uri? = null
    try {
        mux(files, out)
        currentCoroutineContext().ensureActive()
        val uri =
            dest
                ?: run {
                    val folder = requireNotNull(tree)
                    val parent =
                        DocumentsContract.buildDocumentUriUsingTree(
                            folder,
                            DocumentsContract.getTreeDocumentId(folder),
                        )
                    requireNotNull(
                            DocumentsContract.createDocument(resolver, parent, "video/mp4", name)
                        )
                        .also { pending = it }
                }
        resolver.openOutputStream(uri, "wt")!!.use { sink ->
            out.inputStream().use { source ->
                val buf = ByteArray(131072)
                while (true) {
                    currentCoroutineContext().ensureActive()
                    val n = source.read(buf)
                    if (n < 0) break
                    sink.write(buf, 0, n)
                }
            }
        }
        pending = null
        created(uri)
    } finally {
        pending?.let { runCatching { DocumentsContract.deleteDocument(resolver, it) } }
        out.delete()
    }
}

// Only explicit actions create a request. Editing a draft invalidates the previous result.
private class ParseRequest(val text: String, val page: Int)

@Composable
fun BiliPage(shared: String, back: () -> Unit, onBusy: (Boolean) -> Unit) {
    val ctx = LocalContext.current
    val scope = rememberCoroutineScope()
    var input by remember { mutableStateOf(shared) }
    var video by remember { mutableStateOf<Video?>(null) }
    var cover by remember { mutableStateOf<Bitmap?>(null) }
    var request by remember { mutableStateOf<ParseRequest?>(null) }
    var loading by remember { mutableStateOf(false) }
    var progress by remember { mutableFloatStateOf(0f) }
    var activeTitle by remember { mutableStateOf("") }
    var result by remember { mutableStateOf("") }
    var failed by remember { mutableStateOf(emptySet<Int>()) }
    var finished by remember { mutableIntStateOf(0) }
    var folderOptions by remember { mutableStateOf(false) }
    val scroll = rememberScrollState()
    var part by remember { mutableIntStateOf(0) }
    var streams by remember { mutableStateOf<Stream?>(null) }
    var quality by remember { mutableIntStateOf(0) }
    var status by remember { mutableStateOf("") }
    var download by remember { mutableStateOf<Job?>(null) }
    val prefs = remember { ctx.getSharedPreferences("videos", 0) }
    var tree by remember { mutableStateOf(prefs.getString("tree", null)?.let { Uri.parse(it) }) }
    var saved by remember { mutableStateOf(prefs.getString("last", null)?.let { Uri.parse(it) }) }
    val page = request?.page ?: 1
    var expanded by remember { mutableStateOf(false) }
    var selected by remember { mutableStateOf(setOf<Int>()) }
    var ask by remember { mutableStateOf(false) }
    fun reset() {
        request = null
        video = null
        streams = null
        cover = null
        loading = false
        selected = emptySet()
        expanded = false
        status = ""
        result = ""
        failed = emptySet()
    }
    fun edit(text: String) {
        if (download != null) return
        reset()
        input = text.take(4096)
    }
    fun submit(number: Int) {
        if (download != null || input.isBlank() || loading) return
        reset()
        request = ParseRequest(input.trim(), number)
        loading = true
        scope.launch { scroll.scrollTo(0) }
    }
    fun startView(uri: Uri, type: String) {
        runCatching {
                ctx.startActivity(
                    Intent(Intent.ACTION_VIEW)
                        .setDataAndType(uri, type)
                        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                )
            }
            .onFailure {
                android.widget.Toast.makeText(
                        ctx,
                        "无法打开，请检查文件和访问权限",
                        android.widget.Toast.LENGTH_SHORT,
                    )
                    .show()
            }
    }
    fun openFolder(dir: Uri) {
        startView(
            DocumentsContract.buildDocumentUriUsingTree(
                dir,
                DocumentsContract.getTreeDocumentId(dir),
            ),
            DocumentsContract.Document.MIME_TYPE_DIR,
        )
    }
    SideEffect { onBusy(download != null) }
    BackHandler(download != null) { ask = true }
    fun releaseVideoFolder(uri: Uri) {
        val games = ctx.getSharedPreferences("library", 0).getString("tree", null)
        val read = if (games == uri.toString()) 0 else Intent.FLAG_GRANT_READ_URI_PERMISSION
        ctx.contentResolver.releasePersistableUriPermission(
            uri,
            read or Intent.FLAG_GRANT_WRITE_URI_PERMISSION,
        )
    }
    val choose =
        rememberLauncherForActivityResult(OpenDocumentTree()) { uri ->
            if (uri != null)
                runCatching {
                        ctx.contentResolver.takePersistableUriPermission(
                            uri,
                            Intent.FLAG_GRANT_READ_URI_PERMISSION or
                                Intent.FLAG_GRANT_WRITE_URI_PERMISSION,
                        )
                        tree?.takeIf { it != uri }?.let { runCatching { releaseVideoFolder(it) } }
                        tree = uri
                        prefs.edit().putString("tree", uri.toString()).apply()
                    }
                    .onFailure { status = "无法保留目录权限，请重新选择" }
        }
    fun start(destination: Uri?, retry: Set<Int> = emptySet()) {
        if (download != null) return
        val v = video ?: return
        val target = streams ?: return
        val wanted = target.videos.getOrNull(quality)?.label
        val folder = tree
        val batch = retry.ifEmpty { selected }.ifEmpty { setOf(part) }.sorted()
        val pending = batch.toMutableSet()
        progress = 0f
        finished = 0
        failed = emptySet()
        result = ""
        status = "准备下载…"
        download =
            scope.launch {
                var completed = 0
                var failure = ""
                try {
                    withContext(Dispatchers.IO) {
                        batch.forEachIndexed { index, id ->
                            val files = mutableListOf<File>()
                            var created: Uri? = null
                            try {
                                val prefix = "[" + (index + 1) + "/" + batch.size + "]  "
                                progress = index.toFloat() / batch.size
                                status = prefix + "获取轨道…"
                                val item = v.parts[id]
                                activeTitle = item.title
                                val info = if (id == part) target else streams(item)
                                val tracks =
                                    listOfNotNull(
                                        wanted?.let { label ->
                                            info.videos.find { it.label == label }
                                                ?: throw SiteError("该集不支持选定清晰度")
                                        },
                                        info.audio,
                                    )
                                if (tracks.isEmpty()) throw SiteError("没有可用轨道")
                                tracks.forEachIndexed { i, track ->
                                    val f = File.createTempFile("track", "m4s", ctx.cacheDir)
                                    files += f
                                    var time = System.currentTimeMillis()
                                    var last = 0L
                                    fetch(track, f) { bytes, len ->
                                        val now = System.currentTimeMillis()
                                        if (now - time >= 400 || bytes == len) {
                                            if (len > 0)
                                                progress =
                                                    (index +
                                                        (i + bytes.toFloat() / len) / tracks.size) /
                                                        batch.size
                                            status =
                                                prefix +
                                                    "轨道 " +
                                                    (i + 1) +
                                                    "/" +
                                                    tracks.size +
                                                    "   " +
                                                    (if (len > 0) "${bytes*100/len}%"
                                                    else "${bytes/1048576} MB") +
                                                    "   %.2f MB/s"
                                                        .format(
                                                            (bytes - last) * 1000.0 /
                                                                (now - time).coerceAtLeast(1) /
                                                                1048576
                                                        )
                                            last = bytes
                                            time = now
                                        }
                                    }
                                }
                                status = prefix + "正在封装…"
                                val out = File.createTempFile("movie", ".mp4", ctx.cacheDir)
                                muxAndCopy(
                                    files,
                                    out,
                                    destination,
                                    folder,
                                    (if (v.parts.size > 1) "P" + (id + 1) + " " + item.title
                                        else v.title)
                                        .replace('/', '_')
                                        .take(70) + ".mp4",
                                    ctx.contentResolver,
                                ) {
                                    created = it
                                }
                                saved = created
                                prefs.edit().putString("last", created.toString()).apply()
                                pending.remove(id)
                                completed++
                            } catch (e: CancellationException) {
                                throw e
                            } catch (e: Exception) {
                                failure = (e as? SiteError)?.reason ?: "请检查目录权限、网络和存储空间"
                            } finally {
                                files.forEach { it.delete() }
                            }
                        }
                        result =
                            "已保存 " +
                                completed +
                                " / " +
                                batch.size +
                                if (failure.isBlank()) " 集" else " · " + failure
                    }
                } catch (e: CancellationException) {
                    result = "已取消，已保存 " + completed + " 集"
                } finally {
                    finished = completed
                    failed = pending.toSet()
                    status = ""
                    download = null
                    ask = false
                }
            }
    }
    val create =
        rememberLauncherForActivityResult(CreateDocument("video/mp4")) { uri ->
            if (uri != null) start(uri)
        }
    LaunchedEffect(request) {
        val current = request ?: return@LaunchedEffect
        try {
            val v = withContext(Dispatchers.IO) { parseVideo(current.text, current.page) }
            if (current !== request) return@LaunchedEffect
            part = v.index
            video = v
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            if (request === current) status = (e as? SiteError)?.reason ?: "解析失败，请检查视频链接或网络"
        } finally {
            if (request === current) loading = false
        }
    }
    LaunchedEffect(video, part) {
        val v = video ?: return@LaunchedEffect
        val item = v.parts[part]
        cover = null
        cover =
            withContext(Dispatchers.IO) {
                runCatching {
                        val c = connect(item.cover.ifBlank { v.cover })
                        try {
                            val raw = c.inputStream.limited(8388608)
                            val options =
                                BitmapFactory.Options().apply { inJustDecodeBounds = true }
                            BitmapFactory.decodeByteArray(raw, 0, raw.size, options)
                            require(options.outWidth in 1..8192 && options.outHeight in 1..8192)
                            options.inJustDecodeBounds = false
                            options.inSampleSize = (options.outWidth / 720).coerceAtLeast(1)
                            BitmapFactory.decodeByteArray(raw, 0, raw.size, options)
                        } finally {
                            c.disconnect()
                        }
                    }
                    .getOrNull()
            }
    }
    LaunchedEffect(video, part) {
        val v = video ?: return@LaunchedEffect
        streams = null
        status = "正在获取清晰度…"
        quality = 0
        try {
            val item = v.parts[part]
            val loaded = withContext(Dispatchers.IO) { streams(item) }
            if (video !== v || item !== v.parts[part]) return@LaunchedEffect
            streams = loaded
            if (loaded.videos.isEmpty()) quality = -1
            status = ""
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            if (video === v) status = (e as? SiteError)?.reason ?: "获取清晰度失败"
        }
    }
    val idle = download == null
    val count = selected.size.coerceAtLeast(1)
    val folderName =
        tree?.let {
            DocumentsContract.getTreeDocumentId(it).substringAfter(':').ifBlank { "存储根目录" }
        } ?: "每次询问"
    @Composable
    fun FolderRow() {
        Label("请遵守平台规则，仅下载自有或获准下载的内容，禁止商用。", 13, sub)
        Row(
            Modifier.fillMaxWidth()
                .clickable(enabled = idle) { folderOptions = true }
                .padding(vertical = 8.dp),
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            ZuiIcon(Lucide.Folder, null, tint = accent)
            Label("保存到", 13, sub)
            ZuiText(
                folderName,
                Modifier.weight(1f),
                style = TextStyle(fontSize = 14.sp),
                color = ink,
                maxLines = 1,
            )
            ZuiIcon(Lucide.ChevronRight, "编辑保存位置", tint = sub, size = 17.dp)
        }
    }
    ToolHeader("哔哩哔哩下载", back) {
        LoginControls(idle) {
            reset()
            if (input.isNotBlank()) status = "账号已更新，点击解析获取可用清晰度"
        }
    }
    Column(Modifier.fillMaxSize(), horizontalAlignment = Alignment.CenterHorizontally) {
        Column(
            Modifier.weight(1f)
                .widthIn(max = 680.dp)
                .verticalScroll(scroll)
                .padding(horizontal = 16.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            SourceCard(
                input,
                idle,
                loading,
                video != null,
                ::edit,
                paste = {
                    val text =
                        runCatching {
                                ctx.getSystemService(android.content.ClipboardManager::class.java)
                                    .primaryClip
                                    ?.getItemAt(0)
                                    ?.text
                                    ?.take(4096)
                                    ?.toString()
                            }
                            .getOrNull()
                    if (text.isNullOrBlank())
                        android.widget.Toast.makeText(
                                ctx,
                                "剪贴板里没有文字",
                                android.widget.Toast.LENGTH_SHORT,
                            )
                            .show()
                    else edit(text)
                },
                parse = { submit(page) },
            )
            if (idle && status.isNotBlank()) Label(status, 14, accent)
            val v = video
            if (v == null && !loading) {
                CardBox {
                    FolderRow()
                    if (tree == null) Label("选择固定目录后，可直接保存多集视频。", 13, sub)
                    else Action("打开目录") { tree?.let(::openFolder) }
                    saved?.let { uri ->
                        SheetAction(Lucide.File, "播放上次下载") { startView(uri, "video/mp4") }
                    }
                }
                Column(
                    Modifier.padding(horizontal = 6.dp, vertical = 6.dp),
                    verticalArrangement = Arrangement.spacedBy(14.dp),
                ) {
                    Label("支持的内容", 15, ink, true)
                    for ((icon, title, detail) in
                        listOf(
                            Triple(Lucide.Image, "视频与短链", "BV、av、b23.tv、bili2233.cn"),
                            Triple(Lucide.Layers, "多 P、合集与番剧", "预览选集，按需批量保存"),
                            Triple(Lucide.User, "UP 主投稿", "粘贴空间链接，分页选择视频"),
                        )) {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(13.dp),
                        ) {
                            ZuiIcon(
                                icon,
                                null,
                                Modifier.background(accent.copy(.1f), RoundedCornerShape(12.dp))
                                    .padding(10.dp),
                                tint = accent,
                                size = 19.dp,
                            )
                            Column {
                                Label(title, 14, ink, true)
                                Label(detail, 12, sub)
                            }
                        }
                    }
                }
            }
            if (v != null) {
                VideoPreview(v, cover, part, streams?.seconds ?: 0)
                if (idle && (v.parts.size > 1 || v.pages > 1)) {
                    CardBox {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                        ) {
                            ZuiIcon(Lucide.Layers, null, tint = rose, size = 18.dp)
                            Label("共 " + v.parts.size + " 集", 16, ink, true, Modifier.weight(1f))
                            ZuiButton(
                                { expanded = true },
                                variant = ButtonVariant.Secondary,
                                size = ZuiSize.Small,
                            ) {
                                ZuiText(
                                    if (selected.isEmpty()) "选集" else "已选 " + selected.size + " 集"
                                )
                                ZuiIcon(Lucide.ChevronRight, null, size = 15.dp)
                            }
                        }
                        fun preview(i: Int) {
                            if (i != part) {
                                streams = null
                                part = i
                                result = ""
                                failed = emptySet()
                            }
                        }
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            ZuiButton(
                                { preview(part - 1) },
                                enabled = part > 0,
                                iconOnly = true,
                                variant = ButtonVariant.Ghost,
                            ) {
                                ZuiIcon(Lucide.ChevronLeft, "上一集")
                            }
                            ZuiText(
                                "P" + (part + 1) + "  " + v.parts[part].title,
                                Modifier.weight(1f).clickable { expanded = true },
                                style = TextStyle(fontSize = 14.sp),
                                color = ink,
                                maxLines = 2,
                            )
                            ZuiButton(
                                { preview(part + 1) },
                                enabled = part < v.parts.lastIndex,
                                iconOnly = true,
                                variant = ButtonVariant.Ghost,
                            ) {
                                ZuiIcon(Lucide.ChevronRight, "下一集")
                            }
                        }
                        if (v.pages > 1)
                            Row(
                                Modifier.fillMaxWidth(),
                                horizontalArrangement = Arrangement.SpaceBetween,
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                ZuiButton(
                                    { submit(page - 1) },
                                    enabled = page > 1,
                                    variant = ButtonVariant.Secondary,
                                    size = ZuiSize.Small,
                                ) {
                                    ZuiText("上一页")
                                }
                                Label(page.toString() + " / " + v.pages, 13, sub)
                                ZuiButton(
                                    { submit(page + 1) },
                                    enabled = page < v.pages,
                                    variant = ButtonVariant.Secondary,
                                    size = ZuiSize.Small,
                                ) {
                                    ZuiText("下一页")
                                }
                            }
                        if (expanded)
                            PartPicker(
                                v,
                                part,
                                selected,
                                {
                                    selected = it
                                    result = ""
                                    failed = emptySet()
                                },
                                ::preview,
                            ) {
                                expanded = false
                            }
                    }
                }
                streams?.let { stream ->
                    QualityPanel(stream, quality, idle) {
                        quality = it
                        result = ""
                        failed = emptySet()
                    }
                }
            }
        }
        if (!idle) {
            Column(
                Modifier.fillMaxWidth().background(panel).padding(16.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                ZuiText(activeTitle, color = ink, maxLines = 1)
                ZuiProgress(progress)
                Label(status, 13, accent)
                if (ask) Label("取消后会保留已完成的文件。", 13, sub)
                ZuiWrap {
                    if (ask) Action("继续下载", true) { ask = false }
                    Action(if (ask) "确认取消" else "取消下载") {
                        if (ask) download?.cancel() else ask = true
                    }
                }
            }
        } else if (video != null) {
            val stream = streams
            Column(
                Modifier.fillMaxWidth()
                    .background(Color(0xff17253d))
                    .padding(horizontal = 16.dp, vertical = 8.dp),
                verticalArrangement = Arrangement.spacedBy(5.dp),
            ) {
                if (result.isNotEmpty()) {
                    Label(result, 14, if (failed.isEmpty()) Color(0xff76e6d3) else rose, true)
                    ZuiWrap {
                        if (finished > 0)
                            saved?.let { uri -> Action("播放", true) { startView(uri, "video/mp4") } }
                        tree?.let { dir -> Action("打开目录") { openFolder(dir) } }
                        if (failed.isNotEmpty() && tree != null)
                            Action("重试剩余") { start(null, failed) }
                        Action("完成") {
                            result = ""
                            failed = emptySet()
                        }
                    }
                } else {
                    FolderRow()
                    if (stream != null) {
                        val targetIndex = selected.singleOrNull() ?: part
                        val needFolder = count > 1 && tree == null
                        val label =
                            if (count > 1) "下载 " + count + " 集" + if (quality < 0) "音频" else ""
                            else
                                (if (quality < 0) "下载音频" else "下载视频") +
                                    if (targetIndex != part) " P" + (targetIndex + 1) else ""
                        val sizeText =
                            if (count > 1 || targetIndex != part) "按当前规格"
                            else stream.estimate(quality)
                        ZuiButton(
                            {
                                when {
                                    needFolder -> choose.launch(null)
                                    tree != null -> start(null)
                                    else ->
                                        video?.let { v ->
                                            val filename =
                                                if (v.parts.size > 1)
                                                    "P" +
                                                        (targetIndex + 1) +
                                                        " " +
                                                        v.parts[targetIndex].title
                                                else v.title
                                            create.launch(
                                                filename.replace('/', '_').take(70) + ".mp4"
                                            )
                                        }
                                }
                            },
                            Modifier.fillMaxWidth(),
                            background = rose,
                            foreground = Color(0xff291627),
                        ) {
                            ZuiText(if (needFolder) "选择批量保存目录" else label + "  ·  " + sizeText)
                        }
                    }
                }
            }
        }
    }
    ZuiBottomSheet(folderOptions, { folderOptions = false }) {
        Label("保存位置", 18, ink, true)
        Label(folderName, 14, sub)
        SheetAction(Lucide.Folder, if (tree == null) "固定目录" else "更换目录") {
            folderOptions = false
            choose.launch(tree)
        }
        tree?.let { dir ->
            SheetAction(Lucide.ArrowRight, "打开目录") {
                folderOptions = false
                openFolder(dir)
            }
            SheetAction(Lucide.X, "取消固定，每次询问") {
                runCatching { releaseVideoFolder(dir) }
                prefs.edit().remove("tree").apply()
                tree = null
                folderOptions = false
            }
        }
        saved?.let { uri ->
            SheetAction(Lucide.File, "播放上次下载") {
                folderOptions = false
                startView(uri, "video/mp4")
            }
        }
    }
}
