package com.jdjy.rapidgba

import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32
import org.junit.Assert.*
import org.junit.Test

// Independent wire fixture from SAVE_PROFILE.md. No ROM or player data required.
class SaveProfileTest {
    private val offset = 0xfb3040
    private val declaration = "4d54534156453031534f44412d464f4d000002000100020002000200e84349f4"
        .chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    private fun cartridge() = ByteArray(0x1000000).apply {
        "BOKUMONOGBA\u0000A4NJ".toByteArray().copyInto(this, 0xa0)
        "FLASH1M_V103".toByteArray().copyInto(this, 0xfb3000)
        declaration.copyInto(this, offset)
    }

    private fun reject(rom: ByteArray) {
        assertFalse(MineralDiary.flash(rom))
        assertTrue(runCatching { CartridgeSaves(rom) }.exceptionOrNull() is DiaryFailure)
    }

    @Test fun fixedDeclaration() {
        val rom = cartridge()
        // No legacy Thumb entry points. The layout is independent of code placement.
        assertEquals(SaveHardware.FLASH_1M, CartridgeSaves(rom).hardware)
        assertTrue(CartridgeSaves(rom).protectedLayout)
        assertTrue(runCatching { CartridgeSaves(rom).prepare(ByteArray(131072)) }.isFailure)
        assertTrue(runCatching { CartridgeSaves(rom).prepare(ByteArray(32768)) }.isFailure)
        assertFalse(MineralDiary.flash(rom.copyOf(offset)))
        reject(rom.copyOf(offset + 32))
        rom.fill(-1, offset, offset + 32)
        reject(rom) // No declaration and no verified historical implementation.
    }

    @Test fun unsupportedAndDamaged() {
        val rom = cartridge()
        val words = ByteBuffer.wrap(rom).order(ByteOrder.LITTLE_ENDIAN)
        // A damaged declaration must not fall back to valid historical entry points.
        words.putInt(0x6a4, 0x47004800).putInt(0x6a8, 0x08fb0001)
        words.putInt(0x6e4, 0x47004800).putInt(0x6e8, 0x08fb0401)
        for (i in (0xfb3000 until 0xfb300c) + (offset until offset + 32)) {
            val old = rom[i]
            rom[i] = (old.toInt() xor 1).toByte()
            reject(rom)
            rom[i] = old
        }
        for (field in listOf(7, 9, 16, 20, 22, 24, 26)) {
            declaration.copyInto(rom, offset)
            rom[offset + field] = (rom[offset + field].toInt() xor 1).toByte()
            if (field == 22) words.putShort(offset + 26, 3) // V3, readable range 2..3
            val crc = CRC32().apply { update(rom, offset, 28) }
            words.putInt(offset + 28, crc.value.toInt())
            reject(rom)
        }
        rom.fill(-1, offset, offset + 32)
        assertEquals(SaveHardware.FLASH_1M, CartridgeSaves(rom).hardware)
    }
}
