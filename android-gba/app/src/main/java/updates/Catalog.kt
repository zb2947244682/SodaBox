package com.jdjy.updates

internal fun android.content.Context.loadCatalog(locales: android.os.LocaleList, emulator: Boolean): Catalog? {
    val language = locales.getFirstMatch(arrayOf("zh", "ja", "en"))?.language
    val column = when (language) { "en" -> 1; "ja" -> 2; else -> return null }
    fun rows(name: String) = assets.open(name).bufferedReader().use { it.readLines() }
    val common = rows("ReceiptText.tsv")
    return Catalog(if (emulator) common + rows("EmulatorText.tsv") else common, column)
}

internal class Catalog(rows: List<String>, column: Int) {
    private val exact = mutableMapOf<String,String>()
    private val patterns = mutableListOf<Pair<Regex,String>>()
    private val placeholder = Regex("%([123])")

    init {
        for (line in rows) {
            if (line.isBlank()) continue
            val fields = line.replace("\\n","\n").split('\t')
            val key = fields.first()
            if (key.contains("%1")) {
                val pattern = key.split(placeholder).joinToString("(.+?)") { Regex.escape(it) }
                patterns += Regex(pattern) to fields[column]
            } else exact[key] = fields[column]
        }
    }

    fun translate(text: String): String {
        if (text.none { it in '一'..'鿿' }) return text
        val key = text.trim()
        exact[key]?.let { return it }
        exact[key + " ·"]?.let { return it.removeSuffix(" ·") }
        if (key.length > 1024) return text
        for ((pattern, value) in patterns) {
            val match = pattern.matchEntire(key) ?: continue
            return placeholder.replace(value) {
                val part = match.groupValues[it.groupValues[1].toInt()]
                exact[part] ?: part
            }
        }
        if (" · " in key) return key.split(" · ").joinToString(" · ") { translate(it.trim()) }
        if ('\n' in key) return key.lines().joinToString("\n") { translate(it) }
        for (sep in listOf("  ", " ·", "：")) {
            val head = key.substringBefore(sep)
            if (head.length < key.length) exact[head]?.let { return it + " " + key.substringAfter(sep) }
        }
        return text
    }
}
