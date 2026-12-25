#include "card_info.hpp"

#include <string.h>
#include "ff.h"
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "hardware/clocks.h"
#include "config.hpp"
#include "heap_diag.h"
#include "core_stack.h"
#include "board.h"
#include "clock.hpp"
#include "hardware/watchdog.h"
#include "mz_devices.hpp"
#include "fatfs_disk.h"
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

static FILINFO fno;   // shared, ~280 bytes with LFN: never on the ~2 KB core stack

// Watchdog scratch registers survive a watchdog reboot and are cleared at
// power-on (the SDK and bootrom use 4-7)
#define RESTART_COUNT watchdog_hw->scratch[1]
#define RESTART_MARK  watchdog_hw->scratch[2]
static const uint32_t RESTART_MAGIC = 0x52535452;   // "RSTR"
void request_card_restart(void);                     // device.cpp

void card_info(uint8_t out[CARD_INFO_SIZE]) {
    memset(out, 0, CARD_INFO_SIZE);
    out[0] = 3;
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
    static const char* const cfg[4] = { "sd:/mzpico.ini", "flash:/mzpico.ini", "sd:/mzpico.bak", "flash:/mzpico.bak" };
    for (int i = 0; i < 4; i++)
        if (f_stat(cfg[i], &fno) == FR_OK) out[54] |= (uint8_t)(1u << i);
    out[55] = (uint8_t)RESTART_COUNT;
    clock_apply_pending();
    out[56] = clock_source();
    put32(out + 57, clock_ntp_age());
    out[61] = clock_tz_bad() ? 1 : 0;
    out[62] = core_stack_used16(1);
    out[63] = core_stack_used16(0);
}

void card_restart(void) { request_card_restart(); }

void card_restart_now(void) {
    // Not via shutting_down: flash_guard_enter would park this core at the
    // flush. Core 0 does no flash work, so a plain flush is safe here.
    MZDeviceManager::flushAll();
    RESTART_COUNT = RESTART_COUNT + 1;
    RESTART_MARK = RESTART_MAGIC;
    watchdog_reboot(0, 0, 0);
    for (;;) tight_loop_contents();
}

bool card_restart_marker_take(void) {
    bool m = RESTART_MARK == RESTART_MAGIC;
    RESTART_MARK = 0;
    return m;
}

int card_write_default_ini(const char* vol, FIL& f) {
    char ini[16], bak[16];
    if (strcmp(vol, "sd:") && strcmp(vol, "flash:")) return FR_INVALID_NAME;
    strcpy(ini, vol); strcat(ini, "/mzpico.ini");
    strcpy(bak, vol); strcat(bak, "/mzpico.bak");
    bool had = f_stat(ini, &fno) == FR_OK;
    if (had) {
        FRESULT r = f_unlink(bak);
        if (r != FR_OK && r != FR_NO_FILE) return r;
        r = f_rename(ini, bak);
        if (r != FR_OK) return r;
    }
    FRESULT r = f_open(&f, ini, FA_WRITE | FA_CREATE_ALWAYS);
    if (r == FR_OK) {
        UINT bw = 0;
        const UINT n = (UINT)strlen(mzpico_default_ini);
        r = f_write(&f, mzpico_default_ini, n, &bw);
        FRESULT rc = f_close(&f);
        if (r == FR_OK && bw != n) r = FR_DENIED;   // volume full
        if (r == FR_OK) r = rc;
    }
    if (r != FR_OK) {
        // A missing or cut-short mzpico.ini can halt the next boot (or
        // drop [pico_mgr] - no menu): put the old one back
        f_unlink(ini);
        if (had) f_rename(bak, ini);
    }
    return r;
}
