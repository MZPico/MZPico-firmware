// See fw_install.h. Everything here runs from RAM; no libc, no tables, no
// constant data (a switch or a const array would sit in the flash that is
// being erased).
#include "fw_install.h"

#ifdef FWUP_HOST
#define FWUP_RAM
#else
#define FWUP_RAM __attribute__((section(".data.ram_func"))) __attribute__((noinline)) \
    __attribute__((optimize("no-tree-loop-distribute-patterns", "no-jump-tables")))
#endif

FWUP_RAM static uint32_t word(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

FWUP_RAM static uint32_t crc(uint32_t c, const uint8_t* p, uint32_t n) {
    c = ~c;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

FWUP_RAM static bool same(const uint8_t* a, const uint8_t* b, uint32_t n) {
    while (n--) if (*a++ != *b++) return false;
    return true;
}

// Block i of the file into j->block; FWUP_NONE = it is there
FWUP_RAM static enum fwup_result load(struct fwup_job* j, uint32_t i) {
    uint32_t e = 0, k = i;
    while (e < j->extents && k >= j->ext[e].blocks) k -= j->ext[e++].blocks;
    if (e == j->extents || !fwup_hw_read(j->ext[e].lba + k, j->block)) return FWUP_READ;
    if (word(j->block) != 0x0A324655u || word(j->block + 508) != 0x0AB16F30u || word(j->block + 16) != FWUP_PAGE ||
        word(j->block + 20) != i || word(j->block + 12) != 0x10000000u + i * FWUP_PAGE) return FWUP_CHANGED;
    return FWUP_NONE;
}

// Flash sector s of the new firmware into j->sector, 0xFF after its end
FWUP_RAM static bool load_sector(struct fwup_job* j, uint32_t s) {
    const uint32_t per = FWUP_SECTOR / FWUP_PAGE;
    for (uint32_t i = 0; i < per; i++) {
        const uint32_t n = s * per + i;
        uint8_t* const d = j->sector + i * FWUP_PAGE;
        if (n < j->blocks) {
            if (load(j, n) != FWUP_NONE) return false;
            for (uint32_t k = 0; k < FWUP_PAGE; k++) d[k] = j->block[32 + k];
        } else for (uint32_t k = 0; k < FWUP_PAGE; k++) d[k] = 0xFF;
    }
    return true;
}

FWUP_RAM static bool write_all(struct fwup_job* j) {
    const uint32_t per = FWUP_SECTOR / FWUP_PAGE, sectors = (j->blocks + per - 1) / per;
    const uint8_t* const flash = fwup_hw_flash();

    // no valid second stage from here on. Zeros first: a page can always be
    // cleared, while an erase that is cut short leaves anything
    for (uint32_t k = 0; k < FWUP_PAGE; k++) j->sector[k] = 0;
    fwup_hw_program(0, j->sector, FWUP_PAGE);
    fwup_hw_erase(0, FWUP_SECTOR);
    if (sectors > 1) fwup_hw_erase(FWUP_SECTOR, (sectors - 1) * FWUP_SECTOR);

    for (uint32_t s = 1; s < sectors; s++) {
        if (!load_sector(j, s)) return false;
        const uint32_t off = s * FWUP_SECTOR;
        for (int tries = 0; ; tries++) {
            fwup_hw_program(off, j->sector, FWUP_SECTOR);
            if (same(flash + off, j->sector, FWUP_SECTOR)) break;
            if (tries == 3) return false;
            fwup_hw_erase(off, FWUP_SECTOR);
        }
    }

    // the first sector, once the whole new firmware is proven right: the
    // checksum over its bytes to be written and the rest as the flash has it
    if (!load_sector(j, 0)) return false;
    uint32_t len = j->blocks * FWUP_PAGE, c;
    if (len <= FWUP_SECTOR) c = crc(0, j->sector, len);
    else c = crc(crc(0, j->sector, FWUP_SECTOR), flash + FWUP_SECTOR, len - FWUP_SECTOR);
    if (c != j->crc) return false;
    for (int tries = 0; ; tries++) {
        fwup_hw_program(FWUP_PAGE, j->sector + FWUP_PAGE, FWUP_SECTOR - FWUP_PAGE);
        if (same(flash + FWUP_PAGE, j->sector + FWUP_PAGE, FWUP_SECTOR - FWUP_PAGE)) {
            fwup_hw_program(0, j->sector, FWUP_PAGE);
            if (same(flash, j->sector, FWUP_SECTOR)) return true;
        }
        if (tries == 3) return false;
        fwup_hw_erase(0, FWUP_SECTOR);
    }
}

FWUP_RAM enum fwup_result fwup_install(struct fwup_job* j) {
    uint32_t c = 0;
    for (uint32_t i = 0; i < j->blocks; i++) {
        const enum fwup_result r = load(j, i);
        if (r != FWUP_NONE) return r;
        c = crc(c, j->block + 32, FWUP_PAGE);
    }
    if (c != j->crc) return FWUP_CHANGED;
    for (int tries = 0; tries < 3; tries++) if (write_all(j)) return FWUP_DONE;
    return FWUP_LOST;
}
