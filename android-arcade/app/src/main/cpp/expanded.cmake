# Keep stock 32 MiB mirroring (including the Matrix mapper) unless the
# cartridge is a flat 64 MiB image. Patch only the pinned archive's build copies.
foreach(unit gba memory)
    set(src "${root}/src/gba/${unit}.c")
    set(out "${CMAKE_CURRENT_BINARY_DIR}/expanded-${unit}.c")
    file(READ "${src}" code)
    if(unit STREQUAL "gba")
        string(REPLACE "vf->map(vf, SIZE_CART0, MAP_READ)" "vf->map(vf, flatSize, MAP_READ)" code "${code}")
        string(REPLACE "if (gba->pristineRomSize > SIZE_CART0) {"
            "if (gba->pristineRomSize > SIZE_CART0) {
                const size_t flatSize = gba->pristineRomSize == 2 * SIZE_CART0 ? 2 * SIZE_CART0 : SIZE_CART0;" code "${code}")
        string(REPLACE "gba->pristineRomSize = SIZE_CART0;"
            "gba->pristineRomSize = ident == 'M' ? SIZE_CART0 : flatSize;
             if (ident != 'M') gba->memory.romSize = flatSize;" code "${code}")
        string(REPLACE "mappedMemoryFree(gba->memory.rom, SIZE_CART0)"
            "mappedMemoryFree(gba->memory.rom, gba->pristineRomSize > SIZE_CART0 ? gba->pristineRomSize : SIZE_CART0)" code "${code}")
    else()
        # Expanded carts need independent RAM at 02040000-0207FFFF. Retain
        # the original wraparound for standard carts and the stock save layout.
        string(REPLACE "SIZE_WORKING_RAM + SIZE_WORKING_IRAM" "2 * SIZE_WORKING_RAM + SIZE_WORKING_IRAM" code "${code}")
        string(REPLACE "wram[SIZE_WORKING_RAM >> 2]" "wram[(2 * SIZE_WORKING_RAM) >> 2]" code "${code}")
        string(REPLACE "memset(gba->memory.wram, 0, SIZE_WORKING_RAM)" "memset(gba->memory.wram, 0, 2 * SIZE_WORKING_RAM)" code "${code}")
        string(REPLACE "SIZE_WORKING_RAM - " "((memory->romSize > SIZE_CART0 ? 2 : 1) * SIZE_WORKING_RAM) - " code "${code}")
        # Apply the same mapping to byte/halfword/word reads and ROM patches.
        # Instruction fetch already uses the ROM-size-dependent activeMask.
        string(REPLACE "address & (SIZE_CART0 - "
            "address & ((gba->memory.romSize > SIZE_CART0 ? 2 * SIZE_CART0 : SIZE_CART0) - " code "${code}")
        string(REPLACE "void* newRom = anonymousMemoryMap(SIZE_CART0);"
            "size_t capacity = gba->memory.romSize > SIZE_CART0 ? 2 * SIZE_CART0 : SIZE_CART0;
             void* newRom = anonymousMemoryMap(capacity);" code "${code}")
        string(REPLACE "0xFF, SIZE_CART0 - gba->memory.romSize" "0xFF, capacity - gba->memory.romSize" code "${code}")
    endif()
    file(CONFIGURE OUTPUT "${out}" CONTENT "${code}" @ONLY)
    list(REMOVE_ITEM GBA_SRC "${src}")
    list(APPEND GBA_SRC "${out}")
endforeach()
