package com.jdjy.litebox

import java.io.*
import java.nio.ByteBuffer
import java.nio.CharBuffer
import java.nio.charset.Charset
import java.nio.charset.CharacterCodingException
import java.nio.file.Files
import java.nio.file.StandardCopyOption

private const val limit = 2 * 1024 * 1024
private val extensions = "txt text log md markdown json jsonl xml csv tsv yaml yml ini conf cfg properties html htm css js ts py kt java c cpp h sh sql toml".split(" ").toSet()
internal fun isText(name: String, mime: String = "") =
    name.substringAfterLast('.', "").lowercase() in extensions || mime.startsWith("text/") ||
        mime in setOf("application/json", "application/xml", "application/xhtml+xml")
internal fun isHtml(name: String, mime: String = "") =
    name.substringAfterLast('.', "").lowercase() in setOf("htm", "html") ||
        mime in setOf("text/html", "application/xhtml+xml")

private fun readLimited(input: InputStream): ByteArray = input.use {
    val data = ByteArrayOutputStream()
    val buffer = ByteArray(16384)
    while (true) {
        val n = it.read(buffer)
        if (n < 0) break
        require(data.size() + n <= limit) { "编辑器支持 2 MB 以内的文本文件" }
        data.write(buffer, 0, n)
    }
    data.toByteArray()
}

internal class TextDocument(input: InputStream) {
    private val original = readLimited(input)
    private val bom = listOf(byteArrayOf(-17, -69, -65), byteArrayOf(-1, -2), byteArrayOf(-2, -1))
        .firstOrNull { original.size >= it.size && original.copyOf(it.size).contentEquals(it) } ?: byteArrayOf()
    private fun decode(charset: Charset) = charset.newDecoder()
        .decode(ByteBuffer.wrap(original, bom.size, original.size - bom.size)).toString()
    val encoding = when (bom.firstOrNull()?.toInt()) {
        -1 -> Charsets.UTF_16LE
        -2 -> Charsets.UTF_16BE
        else -> if (bom.isEmpty() && runCatching { decode(Charsets.UTF_8) }.isFailure)
            Charset.forName("GB18030") else Charsets.UTF_8
    }
    private val raw = decode(encoding)
    private val crlf = "\r\n" in raw && '\n' !in raw.replace("\r\n", "")
    val text = if (crlf) raw.replace("\r\n", "\n") else raw

    init { require('\u0000' !in raw) { "此文件不是可编辑的文本" } }

    fun encode(value: String): ByteArray {
        if (value == text) return original
        val normalized = if (crlf) value.replace("\r\n", "\n").replace("\n", "\r\n") else value
        val data = try {
            encoding.newEncoder().encode(CharBuffer.wrap(normalized))
        } catch (_: CharacterCodingException) {
            error("有字符无法用原编码保存")
        }
        require(data.remaining() + bom.size <= limit) { "保存内容超过 2 MB" }
        return bom + ByteArray(data.remaining()).also { data.get(it) }
    }

    fun save(file: File, value: String) {
        val bytes = encode(value)
        val tmp = File.createTempFile(".soda-edit-", ".tmp", file.parentFile!!)
        try {
            tmp.outputStream().use { it.write(bytes); it.fd.sync() }
            check(readLimited(file.inputStream()).contentEquals(original)) { "原文件已被其他应用修改，请另存副本" }
            Files.move(tmp.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
        } finally {
            tmp.delete()
        }
    }
}
