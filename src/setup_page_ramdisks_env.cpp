// What the RAM disks page (setup_page_ramdisks.hpp) asks the card: the heap
// the RAM disks can have, and the image's file and volume. FatFS only, so
// the unicard host harness runs the file part as it is; the heap figure is
// the firmware's (the harness sets rd_sim_ram_free).
//
// The heap figure is measured, not modelled: what is free now, plus what
// the RAM disks of this boot hold - everything else (the other devices,
// the WiFi stack, the ini copy) took its share at this boot and takes it
// again at the next. It is as good as the rest of the configuration is
// unchanged; the page keeps RAM_MARGIN away from it. The ini check's model
// (issue #32, ini_check.cpp) predicts the same from the ini alone and can
// replace this function.
#include "setup_page_ramdisks.hpp"

#include <string.h>
#include <strings.h>
#include "ff.h"

#ifndef UNICARD_HOST_SIM
#include "heap_diag.h"
#include "mz_devices.hpp"
#include "ramdisk.hpp"
#include "pico_rd.hpp"
#include "cow_disk.hpp"
#endif

namespace rdpage {

#ifdef UNICARD_HOST_SIM
uint32_t rd_sim_ram_free = 0;          // the test's heap

uint32_t rd_ram_free(const char*, const char*, const char*) { return rd_sim_ram_free; }
#else
uint32_t rd_ram_free(const char* ini, const char* sec_a, const char* sec_b) {
    // the caller holds the ini text on the heap while the page is built
    uint32_t n = heap_diag_free() + (ini ? static_cast<uint32_t>(strlen(ini)) + 9 : 0);
    // the disks in RAM, and their file sources
    for (const char* sec : { sec_a, sec_b }) {
        MZDevice* dev = MZDeviceManager::findRunning(sec);
        if (!dev) continue;
        const bool paged = !strncasecmp(sec, RAMDISK_ID, sizeof(RAMDISK_ID) - 1);
        n += paged ? static_cast<RamDisk*>(dev)->heapHeld() : static_cast<PicoRD*>(dev)->heapHeld();
    }
    // the card's one cow disk: its pool and tables
    if (CowDisk::card() && CowDisk::card()->store.ready()) n += CowDisk::card()->store.ramBytes();
    return n;
}
#endif

static FILINFO g_fno;                  // ~280 bytes with LFN: not on the ~2 KB core stack

int rd_stat(const char* path, uint32_t* size) {
    *size = 0;
    const FRESULT r = f_stat(path, &g_fno);
    if (r == FR_OK) {
        if (g_fno.fattrib & AM_DIR) return ST_DIR;
        *size = static_cast<uint32_t>(g_fno.fsize);
        return ST_FILE;
    }
    if (r == FR_NO_FILE) return ST_MISSING;
    if (r == FR_NO_PATH || r == FR_INVALID_NAME) return ST_NO_DIR;
    return ST_NO_VOLUME;               // not mounted, no card, no such drive
}

bool rd_vol_free_kb(const char* path, uint32_t* kb) {
    char vol[8];
    const char* colon = strchr(path, ':');
    if (!colon || colon - path > 5) return false;
    memcpy(vol, path, static_cast<size_t>(colon - path) + 1);
    vol[colon - path + 1] = 0;
    DWORD nclst = 0;
    FATFS* fs = nullptr;
    if (f_getfree(vol, &nclst, &fs) != FR_OK || !fs) return false;
    *kb = static_cast<uint32_t>(static_cast<uint64_t>(nclst) * fs->csize / 2);   // 512-byte sectors
    return true;
}

}  // namespace rdpage
