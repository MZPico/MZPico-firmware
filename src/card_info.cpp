#include "card_info.hpp"

#include <string.h>
#include "ff.h"
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "hardware/clocks.h"
#include "config.hpp"
#include "heap_diag.h"
#include "board.h"
#include "hw_config.h"   // sd_get_by_num (C++-guarded header)

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

// Size and free space of a mounted volume in KB; false when not mounted
static bool volume_kb(const char* vol, uint32_t* total, uint32_t* freek) {
    DWORD nclst = 0;
    FATFS* fs = nullptr;
    if (f_getfree(vol, &nclst, &fs) != FR_OK || !fs) return false;
    const uint32_t sect_per_kb_x2 = fs->csize;          // sectors per cluster (512-byte sectors)
    *total = (uint32_t)((uint64_t)(fs->n_fatent - 2) * sect_per_kb_x2 / 2);
    *freek = (uint32_t)((uint64_t)nclst * sect_per_kb_x2 / 2);
    return true;
}

void card_info(uint8_t out[CARD_INFO_SIZE]) {
    memset(out, 0, CARD_INFO_SIZE);
    out[0] = 1;
#ifdef BOARD_DELUXE
    out[1] |= 0x01;
#endif
#ifdef USE_PICO_W
    out[1] |= 0x80;
#endif
    out[2] = (uint8_t)(PICO_FLASH_SIZE_BYTES / (1024 * 1024));
    if (picoConfigPath.rfind("sd:", 0) == 0) out[3] = 1;
    else if (picoConfigPath.rfind("flash:", 0) == 0) out[3] = 2;

    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    memcpy(out + 4, id.id, 8);
    put32(out + 12, to_ms_since_boot(get_absolute_time()) / 1000);
    put32(out + 16, heap_diag_free());

    uint32_t t = 0, f = 0;
    if (volume_kb("flash:", &t, &f)) { put32(out + 20, t); put32(out + 24, f); }
    if (volume_kb("sd:", &t, &f)) {
        out[28] = 1;
        put32(out + 30, t); put32(out + 34, f);
        sd_card_t* sd = sd_get_by_num(0);
        if (sd) {
            const uint8_t* cid = sd->state.CID;   // big-endian register image
            out[29] = (uint8_t)sd->state.card_type;
            out[38] = cid[0];
            memcpy(out + 39, cid + 1, 2);
            memcpy(out + 41, cid + 3, 5);
            out[46] = cid[8];
            put32(out + 47, (uint32_t)cid[9] << 24 | (uint32_t)cid[10] << 16 | (uint32_t)cid[11] << 8 | cid[12]);
            out[51] = (uint8_t)(((cid[13] & 0x0F) << 4) | (cid[14] >> 4));
            out[52] = cid[14] & 0x0F;
        }
    }
    out[53] = (uint8_t)(clock_get_hz(clk_sys) / 1000000);
}
