#pragma once
#include "gba.h"
// Original ARM program: display KEYINPUT in mode 3 and mirror its low byte to SRAM.
inline Bytes testCartridge() {
    Bytes rom(512 * 1024);
    rom[0xb2] = 0x96;
    UINT entry = 0xea00002e;
    memcpy(rom.data(), &entry, 4);
    UINT program[] = {0xe3a00301, 0xe59f101c, 0xe1c010b0, 0xe3a02406, 0xe3a0340e, 0xe5904130,
                      0xe5c34000, 0xe1c240b0, 0xeafffffb, 0xe1a00000, 0x403};
    memcpy(rom.data() + 192, program, sizeof program);
    return rom;
}
