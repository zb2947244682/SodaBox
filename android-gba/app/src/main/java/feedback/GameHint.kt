package com.jdjy.feedback

// Placement depends only on the viewport and capture state, never the localized text.
internal fun gameStripHint(message: String, portrait: Boolean, recording: Boolean): String =
    if (portrait && !recording) message else ""
