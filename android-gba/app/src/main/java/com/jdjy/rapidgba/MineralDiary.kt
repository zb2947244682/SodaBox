package com.jdjy.rapidgba

import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32

internal class DiaryFailure : SaveFailure("日记格式或校验不匹配，未改写存档")

// Layout V2 maps logical 0x4014 to bank 1 + 40, independently of the game release.
internal object MineralDiary : SaveAdapter {
    override fun protectsWrites(rom: ByteArray) = flash(rom)

    // Claim recognizable but damaged declarations too, so the generic path cannot
    // turn an unsupported save into a writable cartridge by size alone.
    override fun matches(rom: ByteArray) = rom.has(PROFILE, "MTSAVE") || rom.has(PROFILE + 8, "SODA-FOM") ||
        (mineral(rom) && (rom.has(FLASH, "FLASH1M_V103") || rom.has(0x77f570, "SRAM_V113")))

    override fun hardware(rom: ByteArray) = when {
        flash(rom) -> SaveHardware.FLASH_1M
        legacySram(rom) -> SaveHardware.SRAM
        else -> throw DiaryFailure()
    }

    // Only this exact build has a verified recovery fixture. Never migrate CPU state across ROMs.
    override fun recoverState(handle: Long, state: ByteArray) =
        Engine.idleFlashCopy(handle, state, 0x6ce6f29b)

    override fun validateMigration(source: ByteArray, target: ByteArray) {
        if (source.size != 32768 || target.size != 131072 ||
            (0 until SPLIT).any { source[it] != target[it] } ||
            (SPLIT until source.size).any { source[it] != target[SECOND + it - SPLIT] })
            throw DiaryFailure()
    }

    private const val SPLIT = 0x4014
    private const val SECOND = 0x10028
    private const val HEADER = 0xe7a5c
    private const val ROM_SIZE = 0x1000000
    private const val FLASH = 0xfb3000
    private const val PROFILE = 0xfb3040
    private const val PROFILE_SIZE = 32
    private fun ByteArray.has(offset: Int, text: String) =
        size >= offset + text.length && text.indices.all { this[offset + it].toInt() == text[it].code }
    private fun ByteArray.words() = ByteBuffer.wrap(this).order(ByteOrder.LITTLE_ENDIAN)
    private fun mineral(rom: ByteArray) = rom.size == ROM_SIZE &&
        rom.has(0xa0, "BOKUMONOGBA\u0000A4NJ")

    private fun undeclared(rom: ByteArray) = rom.size == ROM_SIZE &&
        (PROFILE until PROFILE + PROFILE_SIZE).all { rom[it] == (-1).toByte() }

    private fun declaresV2(rom: ByteArray): Boolean {
        if (!rom.has(PROFILE, "MTSAVE01") || !rom.has(PROFILE + 8, "SODA-FOM")) return false
        val fields = rom.words()
        val crc = CRC32().apply { update(rom, PROFILE, 28) }.value.toInt()
        // Protocol medium 1 is Flash 1 Mbit. It is not mGBA's SavedataType 1 (SRAM).
        return fields.getInt(PROFILE + 28) == crc && fields.getInt(PROFILE + 16) == 131072 &&
            fields.getShort(PROFILE + 20).toInt() == 1 &&
            fields.getShort(PROFILE + 22).toInt() == 2 && // written layout
            fields.getShort(PROFILE + 24).toInt() == 2 && // oldest readable layout
            fields.getShort(PROFILE + 26).toInt() == 2    // newest readable layout
    }

    fun flash(rom: ByteArray): Boolean {
        if (rom.size != ROM_SIZE || !rom.has(FLASH, "FLASH1M_V103")) return false
        if (!undeclared(rom)) return declaresV2(rom)
        if (!mineral(rom)) return false
        val r = rom.words()
        return r.getInt(0x6a4) == 0x47004800 && r.getInt(0x6a8) == 0x08fb0001 &&
            r.getInt(0x6e4) == 0x47004800 && r.getInt(0x6e8) == 0x08fb0401 &&
            r.getInt(0xfb4000) != -1
    }

    fun legacySram(rom: ByteArray) = mineral(rom) && rom.has(0x77f570, "SRAM_V113") &&
        !rom.has(FLASH, "FLASH1M_V103") && undeclared(rom)

    private fun check31(d: ByteArray, from: Int, length: Int): Int {
        var sum = 0
        for (i in from until from + length) sum = sum * 31 + (d[i].toInt() and 255)
        return sum
    }

    // Validate the image the game would see after replaying its two sector journals.
    // Never repair or discard the player's actual journal here.
    private fun recovered(data: ByteArray): ByteArray {
        var result = data
        for (bank in listOf(0, 65536)) {
            val log = bank + 0xf000
            if (data[log + 7].toInt() != 0x5a) continue
            val id = data[log].toInt()
            val copy = bank + 0xe000
            if (id !in 0..13 || data[log + 1].toInt() != id.inv() ||
                data[log + 6] != 0xb4.toByte() || check31(data, copy, 4096) != data.words().getInt(log + 2))
                throw DiaryFailure()
            if (result === data) result = data.clone()
            data.copyInto(result, bank + id * 4096, copy, copy + 4096)
        }
        return result
    }

    private fun validateSlot(d: ByteArray, start: Int) {
        val view = d.words()
        if (view.getInt(start) != 0x34f4) throw DiaryFailure()
        val code = view.getInt(start + 0x34f8)
        val external = d.has(start + 0x3820, "LOC1")
        if (external && d.size != 131072) throw DiaryFailure()
        if (!external && code == (start + 4 until start + 0x34f8).sumOf { d[it].toInt() and 255 }) return
        var hash = 2166136261L.toInt()
        fun block(offset: Int, length: Int) {
            for (i in offset until offset + length)
                hash = (hash xor (d[i].toInt() and 255)) * 16777619
            if (offset != start + 4) hash = hash or Int.MIN_VALUE
        }
        block(start + 4, 0x34f4)
        block(start + 0x3500, 236)
        // Older builds only covered Extra, or the first 300 bytes of Garden.
        val garden = if (external) start - 40 + 0x5000 else start + 0x3820
        if (!external) {
            if (hash == code) return
            val extra = hash
            block(garden, 300)
            if (hash == code) return
            hash = extra
        } else {
            val loc = garden + 600
            if (!d.has(loc, "LC") || d[loc + 2].toInt() != 1 ||
                view.getShort(loc + 4).toInt() !in 101..103 || view.getShort(loc + 6).toInt() != 1533 ||
                check31(d, loc, 1533) != view.getInt(loc + 1533)) throw DiaryFailure()
        }
        val revision = d[garden + 595].toInt() and 255
        val pets = view.getInt(garden + 596)
        if (d[garden + 594].toInt() != 0x4c || revision > 5) throw DiaryFailure()
        block(garden, if (pets == 0 || pets == -1) 596 else 600)
        if (revision >= 1) block(start + 0x3740, 24)
        if (revision >= 2) block(start + 0x3760, 164)
        if (revision >= 3) block(start + 0x3810, 8)
        if (revision >= 4) block(start + 0x3b00, 256)
        if (revision >= 5) block(start + 0x3c00, 104)
        if (hash != code) throw DiaryFailure()
    }

    override fun emptyChip(rom: ByteArray, data: ByteArray): Boolean {
        if (data.size != 131072) return false
        if (data[0] == (-1).toByte()) return data.all { it == (-1).toByte() }
        // After first boot the game writes its header and two zero directory words.
        return (0 until 32).all { data[it] == rom[HEADER + it] } &&
            data.words().getLong(32) == 0L && (40 until data.size).all { data[it] == (-1).toByte() }
    }

    override fun prepare(rom: ByteArray, data: ByteArray): ByteArray {
        if (!matches(rom)) return data
        if (hardware(rom) == SaveHardware.SRAM) {
            if (data.isNotEmpty() && data.size != 32768) throw DiaryFailure()
            return data
        }
        if (data.isEmpty()) return data
        val legacy = data.size == 32768
        if (!legacy && data.size != 131072) throw DiaryFailure()
        if (!legacy && emptyChip(rom, data)) return data
        val image = if (legacy) data else recovered(data)
        if ((0 until 32).any { image[it] != rom[HEADER + it] }) throw DiaryFailure()
        val view = image.words()
        val mask = view.getInt(32)
        if (mask !in 1..3 || view.getInt(36) !in 0..1) throw DiaryFailure()
        if (mask and 1 != 0) validateSlot(image, 40)
        if (mask and 2 != 0) validateSlot(image, if (legacy) SPLIT else SECOND)
        if (!legacy) return data
        return ByteArray(131072) { -1 }.also {
            data.copyInto(it, endIndex = SPLIT)
            data.copyInto(it, SECOND, SPLIT)
        }
    }

    override fun complete(rom: ByteArray, data: ByteArray): Boolean = try {
        data.size == 131072 && data[0xf007].toInt() != 0x5a && data[0x1f007].toInt() != 0x5a &&
            !emptyChip(rom, data) && prepare(rom, data) === data
    } catch (_: DiaryFailure) { false }
}
