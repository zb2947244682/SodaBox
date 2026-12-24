package com.jdjy.rapidgba

internal const val defaultRomUrl = "http://8.141.5.105/roms/牧场物语 - 矿石镇的伙伴们【汽水版】.gba"
private const val previousDefaultRomUrl = "http://8.141.5.105/roms/牧场物语 - 矿石镇的伙伴们【改版】.gba"

internal fun initialRomUrl(saved: String?): String =
    if (saved.isNullOrBlank() || saved == previousDefaultRomUrl) defaultRomUrl else saved
