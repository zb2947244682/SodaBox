package com.jdjy.rapidgba

internal const val remakeRomUrl = "http://8.141.5.105/roms/牧场物语 - 矿石镇的伙伴们（重制版）.gba"
private val retiredFiles = setOf("汽水版","改版").map {
    remakeRomUrl.substringAfterLast('/').replace("（重制版）","【$it】")
}

internal fun retiredPreset(file:String) = retiredFiles.any { it.equals(file,true) }

internal fun initialRomUrl(saved: String?): String {
    if (saved.isNullOrBlank()) return remakeRomUrl
    val url=saved.trim()
    val official=url.substringBeforeLast('/')==remakeRomUrl.substringBeforeLast('/')
    return if (official && retiredPreset(url.substringAfterLast('/'))) remakeRomUrl else saved
}
