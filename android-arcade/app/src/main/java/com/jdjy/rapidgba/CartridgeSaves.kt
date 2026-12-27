package com.jdjy.rapidgba

internal class SaveFailure : IllegalArgumentException("存档与当前游戏不兼容，未改写存档")

// SAF has no common atomic replace operation. A verified pending image survives a process
// interruption. For a reported failure restore the old document and propagate both errors.
internal inline fun writeWithRollback(write: () -> Unit, rollback: () -> Unit) {
    try {
        write()
    } catch (failure: Exception) {
        try { rollback() } catch (restore: Exception) { failure.addSuppressed(restore) }
        throw failure
    }
}
