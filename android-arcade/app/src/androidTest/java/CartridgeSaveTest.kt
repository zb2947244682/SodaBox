package com.jdjy.rapidgba

import java.nio.ByteBuffer
import java.nio.ByteOrder
import org.junit.Test

// Tiny standalone ARM cartridges. No commercial ROM, title, save or SDK is required.
class CartridgeSaveTest {
    @Test fun expandedUpperBank() {
        val code=ByteBuffer.allocate(GBA_ROM_LIMIT).order(ByteOrder.LITTLE_ENDIAN)
        code.putInt(0,0xea00002e.toInt())
        code.put(0xb2,0x96.toByte())
        code.position(0xc0)
        // ARM: fetch a word from 0x0A000100, write low byte to SRAM.
        for(op in listOf(0xe59f000c,0xe5901000,0xe59f2008,0xe5c21000,0xeafffffe,0x0a000100,0x0e000000))
            code.putInt(op.toInt())
        code.putInt(0x100,0x21)
        code.putInt(0x2000100,0x53)
        code.position(0x200)
        code.put("SRAM_V113".toByteArray())
        val h=Engine.open(code.array(),byteArrayOf())
        check(h!=0L)
        try {
            Engine.frame(h,0,2,IntArray(38400),ShortArray(8192))
            check(Engine.dump(h,false)?.first()?.toInt()==0x53)
            val state=requireNotNull(Engine.dump(h,true))
            state[state.lastIndex]=0x57
            check(Engine.restore(h,state))
            check(Engine.dump(h,true)?.last()?.toInt()==0x57)
            check(!Engine.restore(h,state.copyOf(state.size-262144)))
        } finally { Engine.close(h) }
    }

    private fun cartridge(tag: String, size: Int, offset: Int): ByteArray {
        val code = ByteBuffer.allocate(512 * 1024).order(ByteOrder.LITTLE_ENDIAN)
        code.putInt(0, 0xea00002e.toInt()) // b 0x080000c0
        code.put(0xb2, 0x96.toByte())
        code.position(0xc0)
        fun store(address: Int, value: Int, word: Boolean = false) {
            // Load two literals, store a byte or a word, jump over the literals.
            code.putInt(0xe59f0008.toInt()).putInt(0xe59f1008.toInt())
            code.putInt(if (word) 0xe5801000.toInt() else 0xe5c01000.toInt())
            code.putInt(0xea000001.toInt()).putInt(address).putInt(value)
        }
        fun command(cmd: Int) {
            store(0x0e005555, 0xaa)
            store(0x0e002aaa, 0x55)
            store(0x0e005555, cmd)
        }
        if (offset == -1) {
            // First write selects SRAM on an untagged cartridge. With Flash selected it is ignored.
            store(0x0e000020, 0)
            command(0x80)
            store(0x0e005555, 0xaa)
            store(0x0e002aaa, 0x55)
            store(0x0e006000, 0x30)
            command(0xb0)
            store(0x0e000000, 0)
        } else if (tag.startsWith("EEPROM")) {
            // DMA3 sends a write request, block index, eight bytes and a stop bit.
            val addressBits = if (size == 512) 6 else 14
            val data = code.duplicate().order(ByteOrder.LITTLE_ENDIAN)
            data.position(0x800)
            fun bits(n: Int, width: Int) {
                for (i in width - 1 downTo 0) data.putShort(((n ushr i) and 1).toShort())
            }
            bits(2, 2)
            bits(offset / 8, addressBits)
            repeat(8) { bits(0x5a, 8) }
            bits(0, 1)
            store(0x040000d4, 0x08000800, true)
            store(0x040000d8, 0x0d000000, true)
            store(0x040000dc, 0x80400000.toInt() or (67 + addressBits), true)
        } else {
            if (offset >= 65536) {
                command(0xb0)
                store(0x0e000000, 1)
            }
            if (tag.startsWith("FLASH")) command(0xa0)
            store(0x0e000000 + (offset and 65535), 0x5a)
        }
        code.putInt(0xeafffffe.toInt())
        code.position(0x1000)
        code.put(tag.toByteArray())
        return code.array()
    }

    private fun exercise(tag: String, size: Int, offset: Int) {
        val rom = cartridge(tag, size, offset)
        val h = Engine.open(rom, byteArrayOf())
        check(h != 0L)
        val image = IntArray(240 * 160)
        val sound = ShortArray(4096)
        lateinit var instant: ByteArray
        val saved = try {
            var notifications = 0
            repeat(40) { i ->
                Engine.frame(h, 0, 1, image, sound)
                if (Engine.batteryDue(h, i == 0)) {
                    check(i > 0) { "partial write for $tag" }
                    notifications++
                }
            }
            instant = requireNotNull(Engine.dump(h, true))
            check(notifications == 1) { "$tag notifications=$notifications" }
            requireNotNull(Engine.dump(h, false))
        } finally { Engine.close(h) }
        check(saved.size == size && saved[offset].toInt() == 0x5a) { "$tag size=${saved.size}" }
        val reopened = Engine.open(rom, saved)
        check(reopened != 0L)
        try {
            check(saved.contentEquals(Engine.dump(reopened, false)))
            val other = rom.clone().apply { this[0x2000] = 42 }
            val swapped = Engine.open(other, saved)
            check(swapped != 0L)
            try {
                check(!Engine.restore(swapped, instant))
                check(saved.contentEquals(Engine.dump(swapped, false)))
            } finally { Engine.close(swapped) }
            check(Engine.restore(reopened, instant))
            check(saved.contentEquals(Engine.dump(reopened, false)))
            check(Engine.restore(reopened, null))
            repeat(40) { Engine.frame(reopened, 0, 1, image, sound) }
            check(saved.contentEquals(Engine.dump(reopened, false)))
        } finally { Engine.close(reopened) }
    }

    @Test fun commandsAreNotBatteryBytes() {
        val original = ByteArray(131072) { -1 }
        original[0] = 71
        original[32] = 1
        original[0x2aaa] = 0
        original[0x5555] = 0
        fun execute(tag: String): ByteArray {
            val handle = Engine.open(cartridge(tag, original.size, -1), original)
            check(handle != 0L)
            return try {
                Engine.frame(handle, 0, 4, IntArray(38400), ShortArray(32768))
                requireNotNull(Engine.dump(handle, false))
            } finally { Engine.close(handle) }
        }
        val corrupted = original.clone().apply {
            this[0] = 0
            this[32] = 0
            this[0x2aaa] = 0x55
            this[0x5555] = 0xb0.toByte()
            this[0x6000] = 0x30
        }
        check(execute("").contentEquals(corrupted))
        check(execute("FLASH1M_V103").contentEquals(original))
    }

    @Test fun sram() = exercise("SRAM_V113", 32768, 7)
    @Test fun flash() = exercise("FLASH512_V130", 65536, 9)
    @Test fun flashBank() = exercise("FLASH1M_V103", 131072, 65545)
    @Test fun eeprom() = exercise("EEPROM_V124", 512, 16)
    @Test fun eepromLarge() = exercise("EEPROM_V124", 8192, 4096)
}
