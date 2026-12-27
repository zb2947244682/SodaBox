package com.jdjy.rapidgba

import android.content.Intent
import com.jdjy.download.*
import java.io.File
import java.security.MessageDigest

internal class RomDownloadService : GameDownloadService(queue) {
    companion object {
        val queue = Downloads(7310)
        val status = queue.status
        fun consume(value: DownloadStatus) = queue.consume(value)
    }
    override val home = HomeActivity::class.java
    override val limit = 4L shl 30
    override suspend fun prepareDownload(src: File, name: String): File {
        val signature = src.inputStream().use { it.read() == 80 && it.read() == 75 && it.read() == 3 && it.read() == 4 }
        val filename = if (signature) "package.zip" else {
            if (!fitsRomStorage(src.length())) throw InvalidGame("ROM 最大 64 MiB")
            if (name.endsWith(".gba", true)) name else "$name.gba"
        }
        return File(src.parentFile, filename).also {
            if (it.name != filename || !src.renameTo(it)) throw InvalidGame("无法暂存下载文件")
        }
    }
    override fun formats(platform: String) = setOf("gba")
    override suspend fun save(intent: Intent, game: File): String {
        return try {
            if (game.extension == "zip") {
                val tree = requireNotNull(intent.data)
                return importGameZip(this, tree, android.net.Uri.fromFile(game)) { name ->
                    val root = android.provider.DocumentsContract.getTreeDocumentId(tree)
                    if (children(contentResolver, tree, root).any {
                        it.first.name.equals(name, true) || it.first.name.equals(gameBase(name), true)
                    } && !confirmOverwrite(name)) throw InvalidGame("已取消覆盖，原游戏已保留。")
                    false
                }
            }
            val bytes = game.readBytes()
            saveReceivedRom(contentResolver, requireNotNull(intent.data), game.name, bytes,
                MessageDigest.getInstance("SHA-256").digest(bytes), ::confirmOverwrite)
        } catch (e: ReceiveFailure) {
            throw InvalidGame(e.reason)
        } catch (_: RomConflict) {
            throw InvalidGame("同名目录冲突，原文件已保留")
        }
    }
}
