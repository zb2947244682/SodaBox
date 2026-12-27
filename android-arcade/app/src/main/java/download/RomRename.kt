package com.jdjy.download

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract as D
import java.io.File

private data class Move(val parent: Uri, val old: String, val new: String, val uri: Uri)

internal fun Context.renameRom(platform: String, tree: Uri?, key: String, name: String,
                               base: String, cache: File?): String {
    val stem = name.substringBeforeLast('.')
    val target = base + name.substring(stem.length)
    require(base.isNotBlank() && !base.startsWith('.') && !base.endsWith('.') &&
        base.none { it.isISOControl() || it in "/\\:*?\"<>|" } && target.toByteArray().size <= 255) {
        "请输入有效的 ROM 名称，不含扩展名或路径"
    }
    if (name == target) return key
    val cr = contentResolver
    val plan = mutableListOf<Move>()
    val root = tree?.let { cr.list(it) }.orEmpty()
    fun schedule(parent: Uri, entries: Map<String, Item>, old: String, new: String) {
        require(entries.keys.none { it.equals(new, true) }) { "已存在 $new，请换一个名称" }
        plan.add(Move(parent, old, new, entries.getValue(old).uri))
    }
    if (tree != null) {
        val rom = checkNotNull(root[name]) { "找不到原 ROM，请刷新游戏库" }
        check(!rom.dir && (cache != null || rom.uri.toString() == key)) { "游戏目录已变化，请刷新" }
        check(root.keys.none { it.equals(base, true) }) { "已存在同名目录或文件" }
        val folder = root[stem]?.takeIf { it.dir }
        if (folder != null) {
            val children = cr.list(folder.uri)
            for (child in children.keys) {
                if (child.startsWith(stem) && child.length > stem.length && child[stem.length] in ".-_") {
                    schedule(folder.uri, children, child, base + child.drop(stem.length))
                }
            }
            schedule(tree, root, stem, base)
        }
        for (suffix in listOf(".sav", ".state") + (1..9).map { ".slot-$it.state" }) {
            if (root[stem + suffix]?.dir == false) schedule(tree, root, stem + suffix, base + suffix)
        }
        schedule(tree, root, name, target)
    }
    val moved = linkedMapOf<Move, Uri>()
    val newFile = cache?.resolveSibling(target)
    try {
        for (step in plan) {
            val uri = checkNotNull(D.renameDocument(cr, step.uri, step.new)) { "无法修改 ${step.old}" }
            moved[step] = uri
            check(uri.storageId() == step.parent.storageId() + "/" + step.new) { "目录未接受指定名称" }
        }
        if (cache != null && cache != newFile) {
            check(newFile != null && !newFile.exists() && cache.renameTo(newFile)) { "本地 ROM 改名失败" }
        }
    } catch (e: Exception) {
        var restored = true
        for ((step, uri) in moved.entries.reversed()) {
            if (runCatching { D.renameDocument(cr, uri, step.old) == step.uri }.getOrNull() != true) restored = false
        }
        check(restored) { "改名未完全恢复，请检查游戏目录" }
        throw e
    }
    val sources = gameSources()
    val oldKey = originKey(platform, tree, name)
    sources.edit().putString(originKey(platform, tree, target), sources.getString(oldKey, null)).remove(oldKey).apply()
    if (cache != null) {
        getSharedPreferences("sourceNames", 0).edit().putString(key, target)
            .remove("stamp:" + root[name]?.uri).apply()
        return key
    }
    val newKey = moved.values.last().toString()
    val ds = getSharedPreferences("nds", 0)
    if (platform == "NDS") {
        val edit = ds.edit()
        if (ds.getString("last", null) == name) edit.putString("last", target)
        for (p in listOf("gba", "gbaName", "gbaSave", "gbaSaveName")) {
            edit.putString("$p:$base", ds.getString("$p:$stem", null)).remove("$p:$stem")
        }
        edit.apply()
    } else {
        val prefs = getSharedPreferences("library", 0)
        if (prefs.getString("lastRomUri", null) == key)
            prefs.edit().putString("lastRomUri", newKey).putString("lastRomTitle", base).apply()
        val edit = ds.edit()
        for ((k, value) in ds.all) {
            if (k.startsWith("gba:") && value == key)
                edit.putString(k, newKey).putString("gbaName" + k.drop(3), target)
        }
        edit.apply()
    }
    return newKey
}
