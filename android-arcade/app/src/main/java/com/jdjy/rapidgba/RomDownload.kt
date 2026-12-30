package com.jdjy.rapidgba

internal const val remakeRomUrl = "http://8.141.5.105/roms/牧场物语 - 矿石镇的伙伴们（重制版）.gba"
internal const val sodaRomUrl = "http://8.141.5.105/roms/牧场物语 - 矿石镇的伙伴们【汽水版】.gba"
private const val previousDefaultRomUrl = "http://8.141.5.105/roms/牧场物语 - 矿石镇的伙伴们【改版】.gba"

internal fun initialRomUrl(saved: String?): String =
    if (saved.isNullOrBlank() || saved == previousDefaultRomUrl) remakeRomUrl else saved
