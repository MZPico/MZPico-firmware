#pragma once
// The part of a firmware update that replaces the firmware (issue #62): it
// runs while the flash holds no firmware, so everything here is in RAM and
// calls only RAM and the boot ROM (scripts/fw_install_check.py verifies that
// in the built image). fw_install.c is the same source on the card and in
// the host test, which cuts the power at every step (tests/fw_update).
//
// The order is what makes a power failure harmless:
//   1. the whole file is read once and compared with the check made before -
//      with the reader used later, and nothing written yet;
//   2. the first flash page (the second stage the boot ROM looks for) is
//      overwritten with zeros, then the firmware is erased;
//   3. everything but the first sector is written and verified, then all but
//      the first page of that sector, and that page last.
// Between 2 and the end of 3 the boot ROM finds no valid second stage and
// starts USB mode (BOOTSEL): the card can be recovered from a PC.
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FWUP_EXTENTS 256                // pieces of the file on the SD card
#define FWUP_SECTOR 4096u
#define FWUP_PAGE 256u

struct fwup_extent { uint32_t lba, blocks; };   // SD block number, length

struct fwup_job {
    uint32_t blocks;                    // of the file: 512 bytes there, 256 in flash
    uint32_t crc;                       // of the payloads (fw_image.hpp crc32)
    uint32_t extents;
    struct fwup_extent ext[FWUP_EXTENTS];
    uint8_t block[512];
    uint8_t sector[FWUP_SECTOR] __attribute__((aligned(4)));
};

enum fwup_result {
    FWUP_NONE = 0,                      // no update since power-on
    FWUP_DONE = 1,
    // nothing was changed:
    FWUP_BUSY = 2,                      // core 0 could not be stopped
    FWUP_READ = 3,                      // the SD card could not be read
    FWUP_CHANGED = 4,                   // the file is not the one that was checked
    // no firmware any more, the card waits in USB mode:
    FWUP_LOST = 5,
};

enum fwup_result fwup_install(struct fwup_job* j);

// Provided by the card (fw_update.cpp) or the test. All in RAM on the card.
bool fwup_hw_read(uint32_t lba, uint8_t* b);                     // one SD block, checked; retries inside
void fwup_hw_erase(uint32_t off, uint32_t len);                  // whole sectors
void fwup_hw_program(uint32_t off, const uint8_t* p, uint32_t len);   // whole pages
const uint8_t* fwup_hw_flash(void);                              // flash offset 0, for reading

#ifdef __cplusplus
}
#endif
