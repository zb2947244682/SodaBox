package com.jdjy.feedback

import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import org.junit.Test

class GbaStorageTest {
    @Test fun slowWriteDoesNotBlockFramesOrQueueStaleSnapshots() {
        val started = CountDownLatch(1)
        val release = CountDownLatch(1)
        val writes = mutableListOf<Int>()
        val writer = BatteryWriter(byteArrayOf(0)) {
            started.countDown()
            check(release.await(3, TimeUnit.SECONDS))
            writes += it.single().toInt()
        }
        writer.offer { byteArrayOf(0) }
        writer.offer { byteArrayOf(1) }
        try {
            check(started.await(3, TimeUnit.SECONDS))
            repeat(100) { writer.offer { error("snapshot requested while busy") } }
        } finally { release.countDown() }
        writer.flush(byteArrayOf(3))
        writer.flush(byteArrayOf(3))
        check(writes == listOf(1, 3))
    }

    @Test fun failedWriteRetriedAndImportForcesReplacement() {
        var attempts = 0
        val writer = BatteryWriter(byteArrayOf(0)) { if (++attempts == 1) error("storage") }
        writer.offer { byteArrayOf(1) }
        check(writer.flush(byteArrayOf(1)).single().toInt() == 1)
        writer.flush(byteArrayOf(1), force = true)
        check(attempts == 3)
    }

    @Test fun saveOncePerLeaveAndSkipDisabledOrUnchangedGames() {
        var saves = 0
        val disabled = LeaveSave(false) { error("disabled") }
        disabled.changed()
        disabled.visibility(true)
        disabled.save()
        val game = LeaveSave(true) { saves++ }
        game.save()
        check(saves == 0)
        game.changed()
        game.visibility(false)
        game.visibility(true)
        game.visibility(true)
        game.save()
        check(saves == 1)
        game.changed()
        game.visibility(true)
        check(saves == 1)
        game.visibility(false)
        game.visibility(true)
        game.changed()
        game.save()
        check(saves == 3)
    }
}
