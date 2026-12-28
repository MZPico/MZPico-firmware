#pragma once
// What a firmware image says about itself, for the update from the SD card
// (issue #62): fw_image.cpp looks for this record in a .uf2 file and compares
// it with the running card's own. It starts a 256-byte flash page, so it is
// the start of a UF2 block's payload and needs no search through the bytes.
//
// Fields are only ever added at the end (`format` stays 1 as long as the old
// ones keep their meaning): every later firmware reads this one's record.
#include <stdint.h>

struct FwMark {
    char magic[16];         // "MZPico firmware", NUL
    uint8_t format;         // 1
    uint8_t board;          // 1 Frugal, 2 Deluxe
    uint8_t flash_mb;       // 2, 16
    uint8_t wifi;           // 1 = the Pico W build
    uint32_t fs_base;       // where flash:/ starts: another one means another layout
    char version[32];       // "v0.9.0", empty = a build without a version
    uint8_t sig[64];        // the file's signature (fw_sign.hpp), all zero = none:
                            // written into the .uf2 by scripts/fw_sign.py
};

// In a file of its own: a compiler that saw the contents could put a second
// copy of the magic somewhere else in the image
extern const FwMark fw_mark;
