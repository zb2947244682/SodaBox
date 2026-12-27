package com.jdjy.arcade

import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.os.Process
import java.io.File
import java.util.zip.ZipFile

/** Plugins contain data only. Never accept a library path or class loader from an intent. */
internal class CorePlugin private constructor(
    val id:String, private val apk:String, val version:String, val code:Long, private val revision:String
) {
    companion object {
        val optional = setOf("ps3")
        fun installed(ctx:Context,id:String):CorePlugin? = try {
            val pm=ctx.packageManager
            if(id !in optional) {
                require(id in setOf("nds","nes","ps2","psx","sfc","psp"))
                val host=pm.getPackageInfo(ctx.packageName,0)
                CorePlugin(id,ctx.applicationInfo.sourceDir,host.versionName.orEmpty(),androidx.core.content.pm.PackageInfoCompat.getLongVersionCode(host),
                    "host-"+androidx.core.content.pm.PackageInfoCompat.getLongVersionCode(host)+"-"+host.lastUpdateTime)
            } else {
            val pkg="com.jdjy.arcade.core.$id"
            val info=pm.getPackageInfo(pkg,PackageManager.GET_META_DATA)
            val app=requireNotNull(info.applicationInfo)
            check(app.enabled && pm.checkSignatures(ctx.packageName,pkg)==PackageManager.SIGNATURE_MATCH)
            check(app.metaData?.getInt("com.jdjy.arcade.CORE_API")==1)
            CorePlugin(id,app.sourceDir,info.versionName.orEmpty(),androidx.core.content.pm.PackageInfoCompat.getLongVersionCode(info),"${androidx.core.content.pm.PackageInfoCompat.getLongVersionCode(info)}-${info.lastUpdateTime}")
            }
        } catch(_:PackageManager.NameNotFoundException) { null }
          catch(_:IllegalStateException) { null }
    }

    fun library(ctx:Context,name:String):String {
        val abi=Build.SUPPORTED_64_BIT_ABIS.first { it=="arm64-v8a" || it=="x86_64" }
        check(Process.is64Bit())
        val dir=File(ctx.codeCacheDir,"cores/$id").apply { mkdirs() }
        val out=File(dir,"$name-$abi-$revision.so")
        if(out.isFile && !out.canWrite()) return out.path
        val temp=File.createTempFile("core-", ".tmp",dir)
        try {
            ZipFile(apk).use { zip ->
                val path=if(id=="nds") "lib/$abi/liblitends.so" else "assets/cores/$abi/lib$name.zip"
                val entry=requireNotNull(zip.getEntry(path))
                temp.outputStream().use { dst ->
                    check(temp.setReadOnly())
                    zip.getInputStream(entry).use { input ->
                        if(id=="nds") check(input.copyTo(dst,262144)==entry.size)
                        else java.util.zip.ZipInputStream(input.buffered(262144)).use { core ->
                            val item=requireNotNull(core.nextEntry)
                            check(item.name=="lib$name.so" && core.copyTo(dst,262144)==item.size)
                        }
                    }
                }
            }
            check(temp.renameTo(out))
            dir.listFiles()?.filter { it!=out && it.extension=="so" }?.forEach { it.delete() }
            return out.path
        } finally { temp.delete() }
    }

    fun installPspResources(sys:File) {
        check(id=="psp")
        val marker=File(sys,".installed-$revision")
        if(marker.exists()) return
        ZipFile(apk).use { archive ->
            val pack=requireNotNull(archive.getEntry("assets/ppsspp.zip"))
            java.util.zip.ZipInputStream(archive.getInputStream(pack)).use { zip ->
                while(true) {
                    val entry=zip.nextEntry ?: break
                    val file=File(sys,entry.name).canonicalFile
                    require(file.toPath().startsWith(sys.canonicalFile.toPath()))
                    if(entry.isDirectory) file.mkdirs() else {
                        file.parentFile!!.mkdirs()
                        file.outputStream().use { zip.copyTo(it) }
                    }
                }
            }
        }
        marker.createNewFile()
    }
}
