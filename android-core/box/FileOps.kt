package com.jdjy.litebox

import java.io.File
import java.nio.file.Files
import java.io.InputStream
import java.io.IOException
import java.util.zip.ZipEntry
import java.util.zip.ZipFile
import java.util.zip.ZipOutputStream

internal fun rangeSelection(items: List<File>, selected: Set<File>, anchor: File?, end: File): Set<File> {
    val a = items.indexOf(anchor)
    val b = items.indexOf(end)
    return if (a < 0 || b < 0) selected + end
    else selected + items.subList(minOf(a, b), maxOf(a, b) + 1)
}

internal fun isApk(name: String) = Regex("""(?i)\.apk(?:\.[0-9]+)*$""").containsMatchIn(name)

internal fun <T> batch(items: List<T>, name: (T) -> String, work: (T) -> Unit) {
    var failed = 0
    val reasons = mutableListOf<String>()
    for (item in items) {
        try {
            work(item)
        } catch (e: Exception) {
            if (e is java.util.concurrent.CancellationException) throw e
            failed++
            if (reasons.size < 8) reasons += name(item) + " · " + (e.message ?: "目录受限或空间不足")
        }
    }
    if (failed > 0) throw IOException("完成 " + (items.size - failed) + " 项，失败 $failed 项\n" + reasons.joinToString("\n"))
}

internal class FileOps(val root: File, private val records: File) {
    val bin = File(root, ".SodaBoxTrash")

    fun checkPath(file: File): File {
        require(file.isAbsolute && file.toPath().startsWith(root.toPath()) && file.canonicalFile == file &&
            !file.path.equals(bin.path, true) && !file.path.startsWith(bin.path + File.separator, true)) { "不支持此路径或符号链接" }
        return file
    }

    fun children(dir: File): List<File> =
        checkPath(dir).listFiles()?.filter { it != bin && !Files.isSymbolicLink(it.toPath()) }
            ?: error("无法读取此目录，请检查权限")

    fun target(dir: File, name: String): File {
        require(name.isNotBlank() && name !in listOf(".", "..") && name.none { it in "/\\\u0000" }) {
            "请输入有效的名称"
        }
        val dest = checkPath(File(checkPath(dir), name))
        require(!dest.exists() && !Files.isSymbolicLink(dest.toPath())) { "已存在同名项目 $name，请改名或选择其他目录" }
        return dest
    }

    private fun source(f: File) {
        require(checkPath(f) != root && (f.isFile || f.isDirectory)) { "文件已移动或无法访问" }
    }

    fun create(dir: File, name: String, folder: Boolean) {
        val dest = target(dir, name)
        check(if (folder) dest.mkdir() else dest.createNewFile()) { "无法创建，请检查权限" }
    }

    private fun move(src: File, dest: File) {
        Files.move(src.toPath(), dest.toPath())
    }

    fun rename(f: File, name: String) {
        source(f)
        move(f, target(f.parentFile!!, name))
    }

    private fun copyTree(f: File, dest: File) {
        source(f)
        if (f.isDirectory) {
            check(dest.mkdir()) { "无法创建 ${dest.name}" }
            val children = f.listFiles() ?: error("无法读取 " + f.path)
            children.forEach { copyTree(it, File(dest, it.name)) }
        } else {
            val size = f.length()
            check(dest.createNewFile()) { "无法创建 " + dest.name }
            val copied = f.inputStream().use { input -> dest.outputStream().use { input.copyTo(it, 65536) } }
            check(size == copied && dest.length() == size) { "文件复制不完整" }
        }
    }

    // Only publish complete files. Never merge with or replace existing user data.
    private fun staged(dest: File, write: (File) -> Unit) {
        val tmp = Files.createTempDirectory(dest.parentFile!!.toPath(), ".soda-").toFile()
        try {
            val out = File(tmp, "data")
            write(out)
            move(out, dest)
        } finally {
            if (tmp.exists()) removeTree(tmp)
        }
    }

    fun importFile(dir: File, name: String, open: () -> InputStream) {
        val dest = target(dir, name)
        staged(dest) { out ->
            open().use { input -> out.outputStream().use { input.copyTo(it, 65536) } }
        }
    }

    // Compare the published copy before removing any source on a failed native move.
    private fun verifyCopy(src: File, dest: File, verified: MutableList<File>) {
        source(src)
        checkPath(dest)
        if (src.isDirectory) {
            val entries = src.listFiles() ?: error("无法读取 " + src.path)
            check(entries.size == dest.list()?.size) { "目录已变化，已保留源目录" }
            entries.forEach { verifyCopy(it, File(dest, it.name), verified) }
        } else {
            check(dest.isFile && src.length() == dest.length())
            src.inputStream().buffered().use { a ->
                dest.inputStream().buffered().use { b ->
                    val left = ByteArray(65536)
                    val right = ByteArray(65536)
                    while (true) {
                        val n = a.read(left)
                        if (n < 0) { check(b.read() == -1); break }
                        check(b.read(right) == n && left.contentEquals(right)) { "副本校验失败，已保留源文件" }
                    }
                }
            }
        }
        verified.add(src)
    }

    fun transfer(files: List<File>, dir: File, cut: Boolean) {
        checkPath(dir)
        batch(files, { it.name }) { f ->
            source(f)
            require(!dir.toPath().startsWith(f.toPath()) &&
                !dir.path.startsWith(f.path + File.separator, true) && !dir.path.equals(f.path, true)) {
                "无法放入自身或子目录"
            }
            val dest = target(dir, f.name)
            if (cut) {
                try {
                    move(f, dest)
                    return@batch
                } catch (e: IOException) {
                    if (dest.exists() || !f.exists()) throw e
                }
            }
            staged(dest) { copyTree(f, it) }
            if (cut) {
                val verified = mutableListOf<File>()
                verifyCopy(f, dest, verified)
                // A newly added child is never part of the deletion list.
                verified.forEach { Files.delete(it.toPath()) }
            }
        }
    }

    fun zip(files: List<File>, name: String) {
        val dest = target(files.first().parentFile!!, if (name.endsWith(".zip", true)) name else "$name.zip")
        staged(dest) { out ->
            ZipOutputStream(out.outputStream().buffered()).use { zip ->
                fun add(f: File, path: String) {
                    source(f)
                    zip.putNextEntry(ZipEntry(if (f.isDirectory) "$path/" else path))
                    if (f.isFile) f.inputStream().use { it.copyTo(zip) }
                    zip.closeEntry()
                    if (f.isDirectory) children(f).forEach { add(it, "$path/${it.name}") }
                }
                files.forEach { add(it, it.name) }
            }
        }
    }

    fun unzip(file: File, dir: File) {
        source(file)
        val dest = target(dir, file.nameWithoutExtension)
        ZipFile(file).use { zip ->
            require(zip.size() in 1..50000) { "压缩包为空或项目过多" }
            staged(dest) { out ->
                check(out.mkdir())
                val entries = zip.entries().asSequence().toList()
                val prefix = dest.name + "/"
                val strip = entries.all { it.name.startsWith(prefix) }
                var budget = minOf(dir.usableSpace - 16L * 1024 * 1024, 8L shl 30)
                val buffer = ByteArray(65536)
                for (entry in entries) {
                    val path = if (strip) entry.name.removePrefix(prefix) else entry.name
                    if (path.isEmpty() && entry.isDirectory) continue
                    require(path.isNotEmpty() && !path.startsWith('/') && '\\' !in path &&
                        path.split('/').none { it == ".." || it == "." }) { "压缩包包含非法路径" }
                    val f = File(out, path)
                    require(f.canonicalFile.toPath().startsWith(out.toPath()))
                    if (entry.isDirectory) {
                        check(f.mkdirs() || f.isDirectory)
                    } else {
                        f.parentFile!!.mkdirs()
                        check(f.createNewFile()) { "压缩包内有重复文件" }
                        zip.getInputStream(entry).use { input ->
                            f.outputStream().use { output ->
                                while (true) {
                                    val n = input.read(buffer)
                                    if (n < 0) break
                                    budget -= n
                                    check(budget >= 0) { "解压超过 8 GB 或空间不足" }
                                    output.write(buffer, 0, n)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Restore destinations come only from the app's private index.
    fun hasLegacyTrash() = !records.list().isNullOrEmpty()

    fun deleted(): List<Pair<File, File>> = records.listFiles().orEmpty().sortedByDescending { it.lastModified() }
        .filter { File(bin, it.name).exists() }.map { it to File(it.readText()) }

    fun dispose(record: File, restore: Boolean) {
        val f = File(bin, record.name)
        require(record.parentFile == records && f.canonicalFile == f && f.exists())
        if (restore) {
            val original = File(record.readText())
            move(f, target(original.parentFile!!, original.name))
        } else removeTree(f)
        record.delete()
    }

    private fun removeTree(f: File) {
        if (!Files.isSymbolicLink(f.toPath()) && f.isDirectory) {
            val entries = f.listFiles() ?: error("无法读取目录 " + f.path)
            batch(entries.toList(), { it.name }, ::removeTree)
        }
        if (!f.delete()) Files.deleteIfExists(f.toPath())
    }

    fun deleteAll(files: List<File>) = batch(files, { it.name }, ::delete)

    fun delete(f: File) {
        source(f)
        removeTree(f)
    }

    fun stats(files: List<File>): String {
        var bytes = 0L
        var folders = 0
        var count = 0
        fun visit(f: File) {
            source(f)
            if (f.isDirectory) {
                folders++
                children(f).forEach(::visit)
            } else {
                count++
                bytes += f.length()
            }
        }
        files.forEach(::visit)
        return "$folders 个文件夹 · $count 个文件\n$bytes 字节"
    }
}
