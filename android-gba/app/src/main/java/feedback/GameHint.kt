package com.jdjy.feedback

internal const val DIARY_UPGRADE_HINT = "日记已升级至 128 KiB，原档已备份"

// Placement depends only on the viewport and capture state, never the localized text.
internal fun gameStripHint(message: String, portrait: Boolean, recording: Boolean): String =
    if (portrait && !recording) message else ""
