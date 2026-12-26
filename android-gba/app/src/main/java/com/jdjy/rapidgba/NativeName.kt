package com.jdjy.feedback

// NdsPlayer loads the signed plugin before constructing the session.
internal fun loadBuiltinEngine() {
    if(!android.app.Application.getProcessName().endsWith(":nds")) System.loadLibrary("litegba")
}
