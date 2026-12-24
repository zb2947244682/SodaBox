package com.jdjy.feedback

import android.content.Context
import androidx.compose.runtime.*
import java.security.MessageDigest
import java.util.concurrent.atomic.AtomicReference
import kotlinx.coroutines.*

internal object GbaNative {
    init { System.loadLibrary(emulatorLibrary) }
    external fun cheats(handle: Long, groups: Array<String>): Int
    external fun ram(handle: Long): ByteArray?
    external fun write(handle: Long, address: Int, width: Int, value: Long): Boolean
}

internal data class Code(val name: String, val lines: String, val on: Boolean = false)

internal object CodeFile {
    const val LIMIT = 131072
    private val raw = Regex("[0-9A-F]{8}:(?:[0-9A-F]{2}|[0-9A-F]{4}|[0-9A-F]{8})")
    private val pair = Regex("[0-9A-F]{8}(?:[0-9A-F]{4}|[0-9A-F]{8})")

    fun code(name: String, text: String, on: Boolean = false): Code {
        val title = name.trim()
        require(title.length in 1..60 && title.none { it.isISOControl() }) { "请输入 1 至 60 字的名称" }
        val lines = java.text.Normalizer.normalize(text, java.text.Normalizer.Form.NFKC).replace('+', '\n').lineSequence().filter { it.isNotBlank() }.mapIndexed { i, row ->
            val hex = row.filterNot { it.isWhitespace() }.uppercase()
            when {
                raw.matches(hex) -> hex
                pair.matches(hex) -> hex.take(8) + " " + hex.drop(8)
                else -> error("「$title」第 ${i+1} 行格式不正确")
            }
        }.toList()
        require(lines.size in 1..128) { "每项需要 1 至 128 行代码" }
        return Code(title, lines.joinToString("\n"), on)
    }

    fun encode(items: List<Code>): String = buildString {
        require(items.size <= 128) { "每个游戏最多保存 128 项" }
        for (item in items) {
            if (!item.on) appendLine("!disabled")
            appendLine("# " + item.name)
            appendLine(item.lines)
        }
    }.also { require(it.toByteArray().size <= LIMIT) { "代码总量超过 128 KiB" } }

    fun decode(text: String, imported: Boolean): List<Code> {
        val result = mutableListOf<Code>()
        var name = ""
        var off = false
        var disabled = false
        val body = StringBuilder()
        fun finish() {
            if (body.isEmpty() && name.isEmpty()) return
            result += code(name.ifEmpty { "金手指 ${result.size+1}" }, body.toString(), !imported && !disabled)
            body.clear()
            name = ""
        }
        for (row in text.removePrefix("\uFEFF").lineSequence()) {
            val line = row.trim()
            when {
                line.isEmpty() || line.startsWith(";") || line.startsWith("//") -> Unit
                line.equals("!disabled", true) -> off = true
                line.startsWith("#") || (line.startsWith("[") && line.endsWith("]")) -> {
                    finish()
                    name = line.removePrefix("#").removeSurrounding("[", "]").trim()
                    disabled = off
                    off = false
                }
                else -> body.appendLine(line)
            }
        }
        finish()
        require(result.isNotEmpty()) { "没有找到代码" }
        encode(result)
        return result
    }
}

internal fun hex(value: Long, digits: Int) = value.toString(16).uppercase().padStart(digits, '0')
internal fun ramAddress(offset: Int) = if (offset < 0x40000) 0x02000000 + offset else 0x03000000 + offset - 0x40000
internal fun ramValue(bytes: ByteArray, offset: Int, width: Int): Long {
    var n = 0L
    for (i in width-1 downTo 0) n = (n shl 8) or (bytes[offset+i].toLong() and 255L)
    return n
}
internal fun inputValue(text: String, width: Int): Long {
    val s = java.text.Normalizer.normalize(text, java.text.Normalizer.Form.NFKC).trim().lowercase()
    val v = if (s.startsWith("0x")) s.drop(2).toLongOrNull(16) else s.toLongOrNull()
    val max = (1L shl (width * 8))-1
    require(v != null && v in 0..max) { "请输入 0 至 $max，十六进制请加 0x" }
    return v
}

internal enum class Match(val title: String) {
    EXACT("等于"), ANY("未知初值"), UP("变大"), DOWN("变小"), DIFFERENT("有变化"), SAME("未变化")
}

internal data class Matches(val bytes: ByteArray, val width: Int, val offsets: IntArray) {
    fun value(at: Int) = ramValue(bytes, at, width)
}

internal fun searchRam(before: Matches?, bytes: ByteArray, width: Int, match: Match, value: Long): Matches {
    require((bytes.size == 0x48000 || bytes.size == 0x400000) && width in listOf(1, 2, 4))
    require(before == null || before.width == width)
    val result = IntArray(before?.offsets?.size ?: (bytes.size / width))
    var size = 0
    for (i in result.indices) {
        val at = before?.offsets?.get(i) ?: i*width
        val current = ramValue(bytes, at, width)
        val keep = when (match) {
            Match.EXACT -> current == value
            Match.ANY -> true
            Match.UP -> current > requireNotNull(before).value(at)
            Match.DOWN -> current < requireNotNull(before).value(at)
            Match.DIFFERENT -> current != requireNotNull(before).value(at)
            Match.SAME -> current == requireNotNull(before).value(at)
        }
        if (keep) result[size++] = at
    }
    return Matches(bytes, width, result.copyOf(size))
}

// A single outstanding menu request. The UI never sees the native pointer.
internal class GbaTools(context: Context, val nds:Boolean=false) {
    fun address(offset:Int) = if(nds) 0x02000000+offset else ramAddress(offset)
    private val prefs = context.getSharedPreferences("gbaTools", 0)
    private var key = ""
    var codes by mutableStateOf(emptyList<Code>())
        private set
    var notice by mutableStateOf("")
    var matches by mutableStateOf<Matches?>(null)
    var width by mutableIntStateOf(2)
    var query by mutableStateOf("")
    var searching by mutableStateOf(false)
    var rewind by mutableStateOf(prefs.getBoolean("rewind", false))
        private set
    val history = Rewind()
    val macros = Macros(prefs)
    var tool by mutableStateOf("")
    var restored = false
    var modified = false
    private val pending = AtomicReference<((Long) -> Unit)?>(null)
    fun process(h: Long) { pending.getAndSet(null)?.invoke(h) }
    suspend fun <T> request(block: (Long) -> T): T {
        val reply = CompletableDeferred<T>()
        val action: (Long) -> Unit = { h ->
            try { reply.complete(block(h)) } catch (e: Exception) { reply.completeExceptionally(e) }
        }
        check(pending.compareAndSet(null, action)) { "请等待上次操作完成" }
        try { return withTimeout(5000) { reply.await() } }
        finally { pending.compareAndSet(action, null) }
    }

    fun load(rom: ByteArray) {
        key = MessageDigest.getInstance("SHA-256").digest(rom).joinToString("") { hex(it.toLong() and 255, 2) }
        runCatching { macros.load(key) }.onFailure { notice = "无法读取按键宏" }
        val text = prefs.getString(key, null) ?: return
        runCatching { codes = CodeFile.decode(text, false) }.onFailure { notice = "无法读取金手指，可重新导入" }
    }

    private fun active(list: List<Code>) = list.filter { it.on }.map { it.lines }.toTypedArray()
    fun attach(h: Long) {
        if (codes.any { it.on } && GbaNative.cheats(h, active(codes)) != 0) {
            codes = codes.map { it.copy(on=false) }
            notice = "部分代码不兼容，已暂停启用"
        }
    }

    suspend fun change(items: List<Code>) {
        val text = CodeFile.encode(items)
        require(items.distinctBy { it.lines }.size == items.size) { "这段代码已存在" }
        val invalid = withContext(Dispatchers.Default) {
            GbaNative.cheats(0, items.map { it.lines }.toTypedArray())
        }
        require(invalid == 0) { "第 $invalid 项代码不完整或核心不支持" }
        val active = active(items)
        request { h ->
            check(GbaNative.cheats(h, active) == 0) { "无法应用代码" }
            codes = items
            prefs.edit().putString(key, text).apply()
        }
    }

    fun setHistory(enabled: Boolean) {
        rewind = enabled
        prefs.edit().putBoolean("rewind", enabled).apply()
        if (!enabled) history.clear()
    }
}
