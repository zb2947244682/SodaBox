package com.jdjy.rapidgba

import android.content.Context
import android.net.Uri
import java.io.File

private val mediaSuffix = Regex(
    """(?:-联机)?-\d{8}-\d{6}-\d{3}(?: \(\d+\))?\.(?:png|mp4)$""", RegexOption.IGNORE_CASE
)

// Only derive the exported path from names. Preserve the URI and the contents.
// A canonical file wins over a stray copy. Never merge two distinct files.
internal fun exportNames(base: String, files: List<Cartridge>): List<Cartridge> {
    val savs = files.filter { file ->
        val name = file.name
        name.endsWith(".sav", true) && !name.endsWith(".pending.sav", true) &&
            !name.endsWith(".before-link.sav", true) && !name.endsWith(".before-import.sav", true)
    }
    val sav = savs.firstOrNull { it.name.equals("$base.sav", true) } ?: savs.singleOrNull()
    val reserved = files.mapTo(sortedSetOf(String.CASE_INSENSITIVE_ORDER)) { it.name }
    return files.map { file ->
        val name = file.name
        val target = when {
            file == sav -> "$base.sav"
            name.endsWith(".state", true) -> base + (stateEnding.find(name)?.value?.lowercase() ?: ".slot-1.state")
            else -> mediaSuffix.find(name)?.let { base + it.value } ?: name
        }
        if (target.equals(name, true) || reserved.add(target)) file.copy(name = target) else file
    }
}

// A picker can return the source file itself. Spool before opening the destination.
internal fun exportBatteryFile(ctx: Context, folder: GameFolder, destination: Uri) {
    val source = folder.exportSav().uri
    if (source == destination) return
    val resolver = ctx.contentResolver
    val tmp = File.createTempFile("battery-", ".sav", ctx.cacheDir)
    try {
        requireNotNull(resolver.openInputStream(source)).use { input ->
            tmp.outputStream().use { input.copyTo(it) }
        }
        tmp.inputStream().use { input ->
            requireNotNull(resolver.openOutputStream(destination, "wt")).use { input.copyTo(it) }
        }
    } finally { tmp.delete() }
}
