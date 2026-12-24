package com.jdjy.rapidgba

import androidx.test.platform.app.InstrumentationRegistry
import com.jdjy.feedback.GbaNative
import org.junit.Assert.*
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder

class DiaryTest {
    private val cache = InstrumentationRegistry.getInstrumentation().targetContext.cacheDir
    private fun fixture(name: String) = cache.resolve(name).readBytes()
    private val game by lazy { fixture("game.gba") }
    private val old by lazy { fixture("original.sav") }

    @Test fun layout() {
        val original = old.clone()
        val image = MineralDiary.prepare(game, old)
        assertArrayEquals(fixture("expected.sav"), image)
        assertArrayEquals(original, old)
        assertSame(image, MineralDiary.prepare(game, image))
        assertSame(old, MineralDiary.prepare(game.clone().apply { this[0xac] = 0 }, old))
        for (i in listOf(0, 32, 36, 40, 0x4014, 0x4100, 0x3500, 40 + 0x3a73, 40 + 0x3b00)) {
            val bad = old.clone().apply { this[i] = (this[i].toInt() xor 64).toByte() }
            assertTrue(runCatching { MineralDiary.prepare(game, bad) }.exceptionOrNull() is DiaryFailure)
        }
        val native = old.clone()
        for (start in listOf(40, 0x4014)) {
            val sum = (start + 4 until start + 0x34f8).sumOf { native[it].toInt() and 255 }
            ByteBuffer.wrap(native).order(ByteOrder.LITTLE_ENDIAN).putInt(start + 0x34f8, sum)
        }
        assertEquals(131072, MineralDiary.prepare(game, native).size)
        for (mask in 1..2) {
            val single = old.clone().apply { this[32] = mask.toByte(); this[36] = (mask - 1).toByte() }
            assertEquals(131072, MineralDiary.prepare(game, single).size)
        }
        assertTrue(runCatching { MineralDiary.prepare(game, ByteArray(0x61000)) }.isFailure)
        assertTrue(runCatching { MineralDiary.prepare(game.clone().apply { this[0x6a4] = 1 }, old) }.isFailure)
    }

    @Test fun backupGuards() {
        val files = mutableMapOf<String, ByteArray>()
        repeat(2) {
            SaveBackup.backup("test", old, files::get) { name, bytes ->
                assertNull(files.put(name, bytes.clone()))
            }
        }
        val name = files.keys.single()
        assertTrue(name.endsWith(".sav.bak"))
        assertArrayEquals(old, files[name])
        files[name] = byteArrayOf(1)
        assertTrue(runCatching {
            SaveBackup.backup("test", old, files::get) { _, _ -> fail("overwrote backup") }
        }.exceptionOrNull() is IllegalStateException)
        assertTrue(runCatching {
            SaveBackup.backup("missing", old, { null }) { _, _ -> }
        }.exceptionOrNull() is IllegalStateException)
    }

    @Test fun mediaAndState() {
        val other = game.clone().apply { this[0xac] = 0 }
        assertEquals(0L, Engine.open(other, old))
        val blank = Engine.open(game, byteArrayOf())
        assertNotEquals(0L, blank)
        try {
            assertEquals(131072, Engine.dump(blank, false)!!.size)
            val state = requireNotNull(Engine.dump(blank, true))
            assertTrue(Engine.restore(blank, state))
            state[8] = (state[8].toInt() xor 1).toByte()
            assertFalse(Engine.restore(blank, state))
        } finally { Engine.close(blank) }
        assertTrue(runCatching { MineralDiary.prepare(game, ByteArray(131072)) }.isFailure)
    }

    private fun runCore(rom: ByteArray, data: ByteArray, check: (Long) -> Unit): ByteArray {
        val h = Engine.open(rom, data)
        assertNotEquals(0L, h)
        try {
            val pixels = IntArray(240 * 160)
            val audio = ShortArray(32768)
            repeat(60) { Engine.frame(h, 0, 4, pixels, audio) }
            check(h)
            return requireNotNull(Engine.dump(h, false))
        } finally { Engine.close(h) }
    }

    // In a temporary ROM copy invoke the game's actual Thumb read/write entry points.
    // Read both logical slots into EWRAM before changing the last-used diary selector.
    private fun driver(write: Boolean): ByteArray {
        val copy = game.clone()
        val code = ByteBuffer.wrap(copy).order(ByteOrder.LITTLE_ENDIAN)
        code.putInt(0, 0xea00002e.toInt()) // b 0x080000c0
        code.position(0xc0)
        fun load(reg: Int, value: Int) {
            code.putInt(0xe59f0000.toInt() or (reg shl 12)).putInt(0xea000000.toInt()).putInt(value)
        }
        fun call(fn: Int, a: Int, b: Int, length: Int) {
            load(0, 0); load(1, a); load(2, b); load(3, length); load(4, fn)
            code.putInt(0xe1a0e00f.toInt()).putInt(0xe12fff14.toInt()) // mov lr, pc; bx r4
        }
        load(13, 0x03007e00)
        call(0x080006e5, 0x02000000, 0, 0x4014)
        call(0x080006e5, 0x02004014, 0x4014, 0x3fec)
        if (write) {
            call(0x080006a5, 36, 0x080000b5, 1)
            call(0x080006a5, 0x8000, 0x02000028, 128)
            call(0x080006a5, 0x11000, 0x02004014, 128)
        }
        code.putInt(0xeafffffe.toInt())
        return copy
    }

    // Private regression fixtures, always supplied as copies in the isolated test cache.
    private fun progress(data: ByteArray, start: Int, season: Int, day: Int, money: Int) {
        val date = data[start + 4 + 17].toInt() and 255
        assertEquals(season, date and 3)
        assertEquals(day, (date shr 2) + 1)
        assertEquals(money, ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN).getInt(start + 4 + 0x1aa8))
    }

    @Test fun upgradeAndStateRegression() {
        val good = fixture("good")
        val bad = fixture("bad")
        val legacy = fixture("333")
        val oldRom = fixture("old.gba")
        assertTrue(MineralDiary.legacySram(oldRom))
        val oldHandle = Engine.open(oldRom, legacy)
        val oldState = try {
            assertNotEquals(0L, oldHandle)
            val snapshot = requireNotNull(Engine.dump(oldHandle, true))
            assertTrue(Engine.restore(oldHandle, snapshot))
            snapshot
        } finally { Engine.close(oldHandle) }
        val upgraded = CartridgeSaves(game).prepare(legacy)
        progress(good, 40, 0, 2, 500)
        progress(upgraded, 40, 0, 2, 6000000)
        assertTrue(MineralDiary.complete(game, upgraded))
        assertTrue(MineralDiary.complete(game, good))
        assertFalse(MineralDiary.complete(game, bad))
        assertTrue(runCatching { MineralDiary.prepare(game, bad) }.exceptionOrNull() is DiaryFailure)
        for (offset in listOf(0x2aaa, 0x5004, 0x5300, 0xf007)) {
            val damaged = good.clone()
            damaged[offset] = if (offset == 0xf007) 0x5a else (damaged[offset].toInt() xor 1).toByte()
            assertFalse(MineralDiary.complete(game, damaged))
        }
        // A committed journal is readable only if both the sector copy and its destination are valid.
        val journal = good.clone()
        good.copyInto(journal, 0xe000, 0, 4096)
        val log = ByteBuffer.wrap(journal).order(ByteOrder.LITTLE_ENDIAN)
        log.put(0xf000, 0).put(0xf001, -1)
        log.putInt(0xf002, good.take(4096).fold(0) { n, b -> n * 31 + (b.toInt() and 255) })
        log.put(0xf006, 0xb4.toByte()).put(0xf007, 0x5a)
        journal[0] = 0
        assertSame(journal, MineralDiary.prepare(game, journal))
        assertFalse(MineralDiary.complete(game, journal))
        journal[0xe000] = 0
        assertTrue(runCatching { MineralDiary.prepare(game, journal) }.isFailure)
        val previous = fixture("3485")
        val wrong = fixture("wrong.state")
        val h = Engine.open(previous, good)
        assertNotEquals(0L, h)
        try {
            val valid = requireNotNull(Engine.dump(h, true))
            assertArrayEquals(valid.copyOfRange(8, 12), wrong.copyOfRange(8, 12))
            assertFalse(Engine.restore(h, wrong))
            val copy = requireNotNull(CartridgeSaves(previous).recoverState(h, wrong))
            assertArrayEquals(fixture("wrong.state"), wrong)
            assertNull(CartridgeSaves(previous).recoverState(h, valid))
            assertNull(CartridgeSaves(previous).recoverState(h, wrong.clone().apply { this[0] = 0 }))
            assertNull(CartridgeSaves(previous).recoverState(h, wrong.copyOf(wrong.size - 1)))
            assertTrue(Engine.restore(h, copy))
            assertArrayEquals(good, Engine.dump(h, false))
            assertTrue(Engine.restore(h, valid))
            assertTrue(Engine.restore(h, null))
            assertArrayEquals(good, Engine.dump(h, false))
        } finally { Engine.close(h) }
        val cold = openGame(game, good, sequenceOf(1 to wrong))
        try {
            assertFalse(Engine.restore(cold.handle, oldState))
            assertNull(CartridgeSaves(game).recoverState(cold.handle, wrong))
            assertEquals(0, cold.slot)
            assertArrayEquals(good, Engine.dump(cold.handle, false))
        } finally { Engine.close(cold.handle) }
    }

    @Test fun declaredLayoutAndHistoricalSaves() {
        val rom = fixture("profile.gba")
        val profile = CartridgeSaves(rom)
        assertEquals(SaveHardware.FLASH_1M, profile.hardware)
        val supported = fixture("good")
        assertSame(supported, profile.prepare(supported))
        assertTrue(runCatching { profile.prepare(fixture("bad")) }.isFailure)
        assertArrayEquals(fixture("expected.sav"), profile.prepare(old))
        profile.verify(profile.prepare(fixture("333")))
        val previous = Engine.open(game, supported)
        assertNotEquals(0L, previous)
        val state = try { Engine.dump(previous, true)!! } finally { Engine.close(previous) }
        val current = Engine.open(rom, supported)
        assertNotEquals(0L, current)
        try {
            assertFalse(Engine.restore(current, state))
            assertNull(profile.recoverState(current, fixture("wrong.state")))
            assertArrayEquals(supported, Engine.dump(current, false))
            assertTrue(Engine.restore(current, Engine.dump(current, true)!!))
        } finally { Engine.close(current) }
    }

    // Use actual menu input, not a patched ROM, for the cross-release round trip.
    @Test fun manualStateToBothDiaries() {
        val previous = fixture("3485")
        val state = fixture("wrong.state")
        val disk = cache.resolve("manual-restart.sav")
        val pixels = IntArray(38400)
        val audio = ShortArray(4096)
        fun play(h: Long, vararg inputs: Pair<Int, Int>) {
            for ((key, count) in inputs)
                repeat(count) { Engine.frame(h, if (it == 0) key else 0, 1, pixels, audio) }
        }
        val coldOnly = InstrumentationRegistry.getArguments().getString("coldOnly") == "true"
        if (!coldOnly) for (slot in 0..1) {
            val h = Engine.open(previous, if (slot == 0) byteArrayOf() else disk.readBytes())
            try {
                play(h, 0 to 120)
                if (slot == 0) assertTrue(MineralDiary.emptyChip(previous, Engine.dump(h, false)!!))
                assertTrue(Engine.restore(h, requireNotNull(CartridgeSaves(previous).recoverState(h, state))))
                play(h, 0 to 30, 8 to 80, 1 to 160, 1 to 50, (slot * 16) to 40, 1 to 130, 1 to 120, 1 to 220)
                val data = requireNotNull(Engine.dump(h, false))
                assertTrue(MineralDiary.complete(previous, data))
                assertEquals(slot, data[36].toInt())
                assertEquals(if (slot == 0) 1 else 3, data[32].toInt())
                disk.writeBytes(data)
            } finally { Engine.close(h) }
        }
        val target = if (InstrumentationRegistry.getArguments().getString("declared") == "true")
            fixture("profile.gba") else game
        for (slot in listOf(0, 1, 0, 1)) {
            val before = disk.readBytes()
            val h = Engine.open(target, before)
            try {
                val direction = if (before[36].toInt() == slot) 0 else if (slot == 0) 32 else 16
                play(h, 0 to 40, 1 to 21, 1 to 56, 8 to 100, 8 to 190, 1 to 163,
                    direction to 107, 1 to 40, 1 to 320)
                val memory = ByteBuffer.wrap(GbaNative.ram(h)!!).order(ByteOrder.LITTLE_ENDIAN)
                assertEquals(0x02004e0c, memory.getInt(0x39094))
                assertEquals(57, memory.get(0x4e0c + 17).toInt())
                assertEquals(25064, memory.getInt(0x4e0c + 0x1aa8))
                play(h, 8 to 80, 1 to 160, 1 to 80, 1 to 80, 1 to 80, 1 to 220)
                val after = requireNotNull(Engine.dump(h, false))
                assertTrue(MineralDiary.complete(target, after))
                progress(after, 40, 1, 15, 25064)
                progress(after, 0x10028, 1, 15, 25064)
                assertEquals(3, after[32].toInt())
                assertEquals(slot, after[36].toInt())
                val other = (1 - slot) * 65536
                assertArrayEquals(before.copyOfRange(other + 40, other + 0xe000),
                    after.copyOfRange(other + 40, other + 0xe000))
                disk.writeBytes(after)
            } finally { Engine.close(h) }
        }
    }

    @Test fun dualBankRestart() {
        val image = MineralDiary.prepare(game, old)
        CartridgeSaves(game).verify(image)
        assertArrayEquals(image, runCore(game, image) {})
        val saved = runCore(driver(true), image) {
            assertArrayEquals(old, GbaNative.ram(it)!!.copyOf(32768))
        }
        val expected = image.clone()
        expected[36] = 0
        old.copyInto(expected, 0x5000, 40, 168)
        old.copyInto(expected, 0x15000, 0x4014, 0x4094)
        assertArrayEquals(expected.copyOfRange(0, 0xe000), saved.copyOfRange(0, 0xe000))
        assertArrayEquals(expected.copyOfRange(65536, 0x1e000), saved.copyOfRange(65536, 0x1e000))
        val file = cache.resolve("restart.sav")
        file.writeBytes(saved)
        assertTrue(MineralDiary.complete(game, saved))
        val rewritten = runCore(driver(true), file.readBytes()) {}
        assertArrayEquals(saved, rewritten)
        runCore(driver(false), rewritten) {
            assertArrayEquals(old.clone().apply { this[36] = 0 }, GbaNative.ram(it)!!.copyOf(32768))
        }
    }
}
