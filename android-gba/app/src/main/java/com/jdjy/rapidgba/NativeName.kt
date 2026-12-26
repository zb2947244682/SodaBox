package com.jdjy.feedback

// Both engines export the same JNI tools. Resolve only the engine owned by this process.
internal val emulatorLibrary: String
    get() = if (android.app.Application.getProcessName().endsWith(":nds")) "litends" else "litegba"
