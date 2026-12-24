package com.jdjy.download

import java.io.*
import java.net.*
import java.util.Locale
import java.util.zip.CRC32
import java.util.zip.ZipFile
import javax.net.ssl.SSLHandshakeException
import kotlinx.coroutines.*

internal class InvalidGame(reason: String) : Exception(reason)

private fun checkGame(ok: Boolean, reason: String) {
    if (!ok) throw InvalidGame(reason)
}

private fun safeName(raw: String): String {
    val leaf = raw.substringAfterLast('/').substringAfterLast('\\').trim()
    checkGame(leaf.isNotBlank() && !leaf.startsWith('.') && leaf.toByteArray().size <= 220 &&
        leaf.none { it.isISOControl() || it in "<>:\"|?*" }, "文件名无效或过长")
    return leaf
}

private fun decode(text: String) = URLDecoder.decode(text.replace("+","%2B"), "UTF-8")

private fun serverName(url: URL, header: String): String {
    val encoded = Regex("""(?i)(?:^|;)\s*filename\*\s*=\s*UTF-8'[^']*'([^;]+)""").find(header)
    val simple = Regex("""(?i)(?:^|;)\s*filename\s*=\s*([^;]+)""").find(header)
    return safeName(encoded?.let { decode(it.groupValues[1].trim()) }
        ?: simple?.groupValues?.get(1)?.trim()?.trim('"')
        ?: decode(url.path.substringAfterLast('/')).ifBlank { "game" })
}

private fun bytes(n: Long) = if(n >= 1048576) String.format(Locale.ROOT,"%.2f MiB",n/1048576.0)
    else if(n>=1024) "${n/1024} KiB" else "$n B"

internal class GameFetch(private val progress: (String) -> Unit) {
    @Volatile private var connection: HttpURLConnection? = null
    fun disconnect() { connection?.disconnect() }

    private suspend fun copy(input: InputStream, dest: File, size: Long, limit: Long, label: String, crc: Long = -1) {
        checkGame(size <= limit, "文件超过限制 " + bytes(limit))
        val checksum = CRC32()
        var total = 0L
        var previous = 0L
        var time = System.nanoTime()
        val buffer = ByteArray(131072)
        dest.outputStream().use { out ->
            while (true) {
                currentCoroutineContext().ensureActive()
                val n = input.read(buffer)
                if (n < 0) break
                total += n
                checkGame(total <= limit, "文件过大")
                try { out.write(buffer,0,n) } catch (_: IOException) { throw InvalidGame("写入失败，请检查存储空间") }
                if(crc>=0) checksum.update(buffer,0,n)
                val now = System.nanoTime()
                val elapsed = (now-time)/1000000L
                if(elapsed>=500 || total==size) {
                    val speed = bytes((total-previous)*1000/maxOf(elapsed,1))
                    val fraction = if(size>0) " / ${bytes(size)} · ${total*100/size}%" else ""
                    progress("$label · $speed/s · ${bytes(total)}$fraction")
                    previous=total
                    time=now
                }
            }
        }
        if(size>=0 && total!=size) throw EOFException("文件不完整")
        checkGame(total>0 && (crc<0 || checksum.value==crc),"文件为空或 ZIP 校验失败")
    }

    suspend fun copyLocal(input:InputStream,dest:File,limit:Long) = copy(input,dest,-1,limit,"读取")
    private suspend fun request(link: String, dest: File, limit: Long): String {
        var url = URL(link.trim().replace(" ","%20"))
        repeat(6) {
            currentCoroutineContext().ensureActive()
            checkGame(url.protocol in listOf("http","https") && url.host.isNotBlank() && url.userInfo==null,
                "仅支持 HTTP 或 HTTPS 直链")
            val http = url.openConnection() as HttpURLConnection
            connection=http
            try {
                http.connectTimeout=10000
                http.readTimeout=15000
                http.instanceFollowRedirects=false
                http.setRequestProperty("Accept-Encoding","identity")
                val status=http.responseCode
                if(status in listOf(301,302,303,307,308)) {
                    val next=URL(url,http.getHeaderField("Location") ?: throw InvalidGame("重定向缺少地址"))
                    checkGame(url.protocol!="https" || next.protocol=="https","拒绝降级到 HTTP")
                    url=next
                    return@repeat
                }
                if(status in listOf(408,425,429) || status in 500..599) throw IOException("HTTP $status")
                checkGame(status==200,"下载失败，HTTP $status")
                checkGame(http.contentType?.substringBefore(';')?.lowercase() !in listOf("text/html","application/json","text/plain"),
                    "链接返回网页或文本，请输入游戏直链")
                val name=serverName(url,http.getHeaderField("Content-Disposition").orEmpty())
                http.inputStream.use { copy(it,dest,http.contentLengthLong,limit,"下载") }
                return name
            } finally { connection=null; http.disconnect() }
        }
        throw InvalidGame("重定向次数过多")
    }

    suspend fun fetch(link:String, dest:File, limit:Long, wait:suspend (Long)->Unit={delay(it)}):String {
        for(attempt in 0..10) {
            progress(if(attempt==0)"正在连接…" else "正在重连 $attempt/10")
            try { return request(link,dest,limit) }
            catch (_: MalformedURLException) { throw InvalidGame("请输入完整的 HTTP 或 HTTPS 直链") }
            catch (_: SSLHandshakeException) { throw InvalidGame("无法验证 HTTPS 证书") }
            catch (_: IOException) {
                currentCoroutineContext().ensureActive()
                dest.delete()
                if(attempt==10) throw InvalidGame("重连 10 次后仍未完成，请检查网络")
                val seconds=(attempt+1)*5
                progress("网络中断，${seconds} 秒后重连（${attempt+1}/10）")
                wait(seconds*1000L)
            }
        }
        error("unreachable")
    }

    suspend fun prepare(src:File, suggested:String, formats:Set<String>, limit:Long): File {
        currentCoroutineContext().ensureActive()
        val head=ByteArray(512)
        val len=src.inputStream().use { it.read(head) }
        val zip = len>=4 && head[0]==80.toByte() && head[1]==75.toByte() && head[2]==3.toByte() && head[3]==4.toByte()
        var name=safeName(suggested)
        val folder=File(src.parentFile,"ready").apply { mkdirs() }
        val game=if(zip && "zip" !in formats) {
            progress("正在检查 ZIP…")
            ZipFile(src).use { archive ->
                checkGame(archive.size() in 1..4096,"ZIP 文件数异常")
                val entry=archive.entries().asSequence().filter { !it.isDirectory &&
                    it.name.substringAfterLast('.',"").lowercase() in formats &&
                    !it.name.startsWith("__MACOSX/") && !it.name.substringAfterLast('/').startsWith(".") }.singleOrNull()
                    ?: throw InvalidGame("ZIP 中需恰好包含一个当前平台的游戏")
                checkGame(!entry.name.startsWith("/") && '\\' !in entry.name && ':' !in entry.name &&
                    ".." !in entry.name.split('/') && entry.size in 1..limit && entry.crc>=0, "ZIP 路径或大小无效")
                name=safeName(entry.name)
                val out=File(folder,name)
                archive.getInputStream(entry).use { copy(it,out,entry.size,limit,"解压",entry.crc) }
                out
            }
        } else {
            if(zip) ZipFile(src).use { checkGame(it.size()>0,"ZIP 为空") }
            if(formats.size==1 && !name.endsWith(".zip",true) && !name.endsWith("."+formats.first(),true)) name+="."+formats.first()
            val ext=name.substringAfterLast('.',"").lowercase()
            checkGame(ext in formats && (ext=="zip")==zip, "文件类型不匹配，请提供游戏或 ZIP 直链")
            File(folder,name).also { checkGame(src.renameTo(it),"无法暂存下载文件") }
        }
        val size=game.length()
        checkGame(size in 1..limit,"游戏大小异常")
        val count=game.inputStream().use { it.read(head) }
        val prefix=String(head,0,maxOf(0,count),Charsets.US_ASCII).trimStart().lowercase()
        checkGame(count>0 && !prefix.startsWith("<") && !prefix.startsWith("{"),"数据不是游戏文件")
        when(game.extension.lowercase()) {
            "gba" -> checkGame(count>=192 && head[0xb2]==0x96.toByte(),"GBA 文件头无效")
            "nds" -> {
                val h=java.nio.ByteBuffer.wrap(head).order(java.nio.ByteOrder.LITTLE_ENDIAN)
                checkGame(count==512 && listOf(32,48).all {
                    val offset=h.getInt(it).toLong()
                    val length=h.getInt(it+12).toLong()
                    offset>=512 && length>0 && offset+length<=size
                },"NDS 文件头或程序长度无效")
            }
        }
        return game
    }
}
