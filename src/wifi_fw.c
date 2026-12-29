// The WiFi chip's firmware is kept packed in flash (#72): 225 KB as 143 KB.
// The driver uploads it to the chip in 64-byte blocks, strictly forward;
// each block is unpacked here (scripts/gen_cyw43_fw.py makes the packed
// image and the driver's call).
//
// RAM: the unpacker's state (5.1 KB) is taken from the heap for the upload
// only. Core 0 starts WiFi after core 1 has created the devices (device.cpp
// waits for it on every Pico W board), so the boot-time heap is settled by
// then; when the block is not to be had the upload fails and WiFi stays off,
// like any other failed start.
// Time: unpacking adds about 0.4 s to the upload (measured as instructions
// on QEMU, 180 MHz); core 0 is busy that much longer at every WiFi start.
#include <stdlib.h>
#include <string.h>
#include "inflate.h"

#define WIFI_FW_BLOCK 64        // CYW43_BUS_MAX_BLOCK_SIZE of the SPI bus (checked in the generated driver)

static inflate_t *g_st;
static uint8_t g_block[WIFI_FW_BLOCK] __attribute__((aligned(4)));

static const uint8_t *give_up(void) {
    free(g_st);
    g_st = NULL;
    return NULL;
}

const uint8_t *mzpico_cyw43_fw_block(const uint8_t *packed, size_t packed_len,
                                     size_t offset, size_t sz, size_t total) {
    if (offset == 0) {
        // a new upload; an earlier one that was broken off left its state
        if (!g_st) g_st = malloc(sizeof *g_st);
        if (!g_st) return NULL;
        inflate_start(g_st, packed, packed_len);
    }
    if (!g_st || sz > sizeof g_block || inflate_tell(g_st) != offset) return give_up();
    size_t got = inflate_read(g_st, g_block, sz);
    if (inflate_failed(g_st)) return give_up();
    memset(g_block + got, 0, sz - got);     // the upload is padded past the image
    if (offset + sz >= total) give_up();    // the last block: the heap gets its 5.1 KB back
    return g_block;
}
