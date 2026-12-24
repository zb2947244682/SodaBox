package com.jdjy.litebox

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract as Docs
import androidx.core.content.FileProvider
import java.io.*
import java.net.*
import java.security.MessageDigest
import java.util.Base64
import java.util.UUID
import kotlinx.coroutines.*

internal val apkChannel=Console("apk","APK","","","apk",0)
internal fun Context.lanTree(c:Console):Uri? {
    val prefs=dsPrefs
    return prefs.getString("tree",null)?.let(Uri::parse)?.takeIf { contentResolver.hasGameDirectory(it) }
}
internal fun Console.accepts(name:String)=name.length in 3..240 &&
    name.none { it.isISOControl() || it in "/\\:*?\"<>|" } &&
    !name.startsWith('.') && name.substringBeforeLast('.').isNotBlank() &&
    name.substringAfterLast('.',"").lowercase() in formats.split(' ')

private fun InputStream.line():List<String> {
    val s=StringBuilder()
    while(s.length<2048) {
        val b=read()
        if(b==10)return s.toString().split(' ')
        check(b in 32..126){"连接中断"}
        s.append(b.toChar())
    }
    error("传输头过长")
}
private fun OutputStream.line(s:String) { write((s+"\n").toByteArray()); flush() }

private suspend fun copyLan(src:InputStream,dst:OutputStream,size:Long,progress:(String)->Unit):ByteArray {
    val digest=MessageDigest.getInstance("SHA-256")
    val buf=ByteArray(256*1024)
    var done=0L
    val meter=com.jdjy.updates.TransferMeter(size,"传输中","正在校验",progress)
    meter.report(0)
    while(done<size) {
        currentCoroutineContext().ensureActive()
        val n=src.read(buf,0,minOf(buf.size.toLong(),size-done).toInt())
        check(n>0){"文件不完整"}
        dst.write(buf,0,n)
        digest.update(buf,0,n)
        done+=n
        meter.report(done)
    }
    return digest.digest()
}

internal fun Context.lanUri(file:File):Uri =
    FileProvider.getUriForFile(this,"$packageName.share",file)

private suspend fun Context.storeLan(c:Console,file:File) {
    if(c.id.endsWith("-zip")) {
        importBundle(consoles.single { it.id==c.id.removeSuffix("-zip") },file)
        return
    }
    if(c==apkChannel) {
        check(packageManager.getPackageArchiveInfo(file.path,0)!=null){"无法识别 APK"}
        return
    }
    val tree=checkNotNull(lanTree(c)){"请先在 "+c.title+" 设置中授权游戏目录"}
    val id=directoryId(tree)
    val parent=Docs.buildDocumentUriUsingTree(tree,id)
    val cr=contentResolver
    check(children(cr,tree,id).none { it.first.name.equals(file.name,true) }){"同名游戏已存在，未覆盖"}
    val temp=checkNotNull(Docs.createDocument(cr,parent,"application/octet-stream","soda-"+UUID.randomUUID()+".part"))
    try {
        checkNotNull(cr.openOutputStream(temp)).use { dst -> file.inputStream().use { it.copyTo(dst) } }
        checkNotNull(Docs.renameDocument(cr,temp,file.name))
    } catch(t:Throwable) {
        runCatching { Docs.deleteDocument(cr,temp) }
        throw t
    }
}

internal suspend fun Context.pcTransfer(socket:Socket,host:String,pin:String,c:Console,send:Cartridge?,
    progress:(String)->Unit):File? = withContext(Dispatchers.IO) {
    require(pin.matches(Regex("[0-9]{8}"))){"请输入电脑显示的 8 位配对码"}
    require(host.split('.').size==4 && host.split('.').all { it.toIntOrNull() in 0..255 && it.all(Char::isDigit) }){"请输入电脑的 IPv4 地址"}
    val address=InetAddress.getByName(host)
    require(address.isSiteLocalAddress || address.isLinkLocalAddress || address.isLoopbackAddress){"仅支持局域网"}
    socket.use {
        it.soTimeout=60000
        it.connect(InetSocketAddress(address,46219),6000)
        val src=DataInputStream(it.getInputStream().buffered())
        val dst=it.getOutputStream().buffered()
        val id=c.id
        if(send!=null) {
            val size=send.bytes
            require(c!=apkChannel && c.accepts(send.name) && size in 16..17179869184L){"文件类型或大小不符合平台"}
            val name=Base64.getEncoder().encodeToString(send.name.toByteArray())
            dst.line("SODA1 $pin PUT $id $size $name")
            check(src.line()==listOf("READY")){"请核对配对码、收发方向和平台"}
            val stream=if(send.uri.scheme=="file") FileInputStream(requireNotNull(send.uri.path))
                else requireNotNull(contentResolver.openInputStream(send.uri))
            stream.use { input -> dst.write(copyLan(input,dst,size,progress)) }
            dst.flush()
            check(src.line()==listOf("OK")){"电脑未确认接收"}
            return@withContext null
        }
        dst.line("SODA1 $pin GET $id")
        val head=src.line()
        check(head.size==4 && head[0]=="OK" && head[1]==id){"请核对配对码、收发方向和平台"}
        val size=head[2].toLong()
        val name=String(Base64.getDecoder().decode(head[3]))
        check(c.accepts(name)){"文件类型不匹配"}
        val dir=cacheDir.resolve(if(c==apkChannel)"received-apks" else "shared-games").resolve(UUID.randomUUID().toString())
        check(size in 16..17179869184L && size*2+16777216<cacheDir.usableSpace){"文件过大或存储空间不足"}
        check(dir.mkdirs())
        val file=dir.resolve(name)
        var keep=false
        try {
            dst.line("READY")
            val hash=file.outputStream().use { out -> copyLan(src,out,size,progress) }
            check(hash.contentEquals(ByteArray(32).also { b -> src.readFully(b) })){"文件校验失败"}
            currentCoroutineContext().ensureActive()
            storeLan(c,file)
            keep=c==apkChannel
            runCatching { dst.line("OK") }
            if(keep)file else null
        } finally { if(!keep)dir.deleteRecursively() }
    }
}
