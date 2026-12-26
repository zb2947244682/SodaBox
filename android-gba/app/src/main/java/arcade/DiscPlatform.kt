package com.jdjy.arcade

import android.content.*
import android.net.Uri
import android.os.*
import android.provider.DocumentsContract as Docs
import android.provider.OpenableColumns
import com.jdjy.rapidgba.children
import kotlinx.coroutines.*
import java.io.File
import java.util.UUID

internal val PSP = DiscPlatform("psp","PlayStation Portable","PPSSPP","ppsspp",
    setOf("iso","cso","pbp","chd","elf"),480f/272)
internal val PS2 = DiscPlatform("ps2","PlayStation 2","Play!","play",
    setOf("iso","chd","cso","isz","elf"),4f/3)

internal class DiscPlatform(
    override val id:String, override val title:String, override val core:String,
    val library:String, override val extensions:Set<String>, val aspect:Float
):LocalPlatform {
    override val formats = extensions.joinToString(" · ") { it.uppercase() }
    override fun unavailable() = if(!Process.is64Bit() ||
        Build.SUPPORTED_64_BIT_ABIS.none { it=="arm64-v8a" || it=="x86_64" }) "需要 64 位 ARM 或 x86 设备" else null

    fun accepts(name:String) = name.substringAfterLast('.',"").lowercase() in extensions &&
        name.substringBeforeLast('.').isNotBlank() && !name.startsWith('.') &&
        name.none { it.isISOControl() || it in "/\\:*?\"<>|" }

    override suspend fun scan(context:Context,folder:Uri) =
        children(context.contentResolver,folder,Docs.getTreeDocumentId(folder))
            .filter { !it.second && accepts(it.first.name) && it.first.bytes != 0L }
            .map { GameFile(it.first.uri,it.first.name,it.first.bytes) }.sortedBy { it.name.lowercase() }

    override suspend fun importFile(context:Context,folder:Uri,uri:Uri,confirm:suspend(String)->Boolean):String {
        val resolver=context.contentResolver
        val (name,size)=resolver.query(uri,arrayOf(OpenableColumns.DISPLAY_NAME,OpenableColumns.SIZE),null,null,null)?.use {
            if(it.moveToFirst()) it.getString(0) to it.getLong(1) else null
        } ?: throw ImportFailure("无法读取游戏文件")
        if(name==null || !accepts(name)) throw ImportFailure("请选择当前平台支持的游戏格式")
        val parent=Docs.getTreeDocumentId(folder)
        if(children(resolver,folder,parent).any { it.first.name.equals(name,true) })
            throw ImportFailure("已存在同名游戏，请重命名后导入")
        val temp=requireNotNull(Docs.createDocument(resolver,Docs.buildDocumentUriUsingTree(folder,parent),
            "application/octet-stream","import-"+UUID.randomUUID()+".part"))
        try {
            copyImage(context,uri,size,requireNotNull(resolver.openOutputStream(temp)))
            requireNotNull(Docs.renameDocument(resolver,temp,name))
        } catch(e:Throwable) {
            runCatching { Docs.deleteDocument(resolver,temp) }
            throw e
        }
        return name
    }
    override fun launch(context:Context,folder:Uri,game:GameFile):Intent {
        val direct=if(context.managed(folder)) context.platformRoot(id) else null
        return Intent(context,DiscPlayer::class.java).setData(game.uri)
            .putExtra("system",id).putExtra("name",game.name).putExtra("size",game.bytes)
            .putExtra("directory",direct?.path)
    }
}

internal suspend fun copyImage(ctx:Context,uri:Uri,size:Long,out:java.io.OutputStream) {
    out.use { target ->
        requireNotNull(ctx.contentResolver.openInputStream(uri)).use { input ->
            val buffer=ByteArray(512*1024)
            var total=0L
            while(true) {
                currentCoroutineContext().ensureActive()
                val count=input.read(buffer)
                if(count<0) break
                target.write(buffer,0,count)
                total+=count
            }
            check(total>0 && (size<=0 || total==size))
        }
    }
}
