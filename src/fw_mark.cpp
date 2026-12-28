#include "fw_mark.hpp"
#include <stddef.h>

#ifndef MZPICO_VERSION
#define MZPICO_VERSION ""
#endif

extern const FwMark fw_mark __attribute__((used, aligned(256))) = {
    "MZPico firmware",
    1,
#ifdef BOARD_DELUXE
    2,
#else
    1,
#endif
    (uint8_t)(PICO_FLASH_SIZE_BYTES / (1024 * 1024)),
#ifdef USE_PICO_W
    1,
#else
    0,
#endif
    MZPICO_FS_BASE,
    MZPICO_VERSION,
    {0},
};
static_assert(offsetof(FwMark, sig) == 56, "scripts/fw_sign.py writes there");
static_assert(sizeof(MZPICO_VERSION) <= sizeof(FwMark::version), "MZPico: the version is too long for fw_mark");
