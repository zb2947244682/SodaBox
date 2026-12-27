package com.jdjy.transfer

import android.content.Intent
import java.util.UUID
import java.util.concurrent.atomic.AtomicReference

// Android can recreate a task with a copy of its original Intent after an APK
// update. Keep the one-use launch request in this process, outside saved state.
private const val SCAN_ID = "com.jdjy.transfer.SCAN_ID"
private val pending = AtomicReference<String?>()

internal fun Intent.forScan(): Intent {
    val id = UUID.randomUUID().toString()
    pending.set(id)
    return putExtra(SCAN_ID, id)
}

internal fun Intent.takeScan(): Boolean {
    val id = getStringExtra(SCAN_ID) ?: return false
    removeExtra(SCAN_ID)
    val current = pending.get() ?: return false
    return current == id && pending.compareAndSet(current, null)
}
