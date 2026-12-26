#pragma once
// "The volume is full" as a FatFS result. FatFS has no code for it: f_write
// answers FR_OK with fewer bytes written. These two follow its last code
// (19) and go to the Z80 as they are, in status byte 3 (mz-comm.c has the
// texts). Reporting FR_DISK_ERR instead made a full flash:/ look like a
// broken card.
#include <strings.h>
#include "ff.h"

constexpr int FF_FLASH_FULL = 20;
constexpr int FF_SD_FULL = 21;
// Setup's file went to flash:/, but sd:/mzpico.ini could not be renamed: the
// card would go on reading that one
constexpr int FF_SD_INI_STAYS = 22;

static inline FRESULT ff_full(const char* path) {
    return static_cast<FRESULT>(strncasecmp(path, "sd", 2) ? FF_FLASH_FULL : FF_SD_FULL);
}
