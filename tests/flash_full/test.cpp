// flash:/ at 0 KB free: found on hardware 2026-12-27 as "Disk error" on
// every Settings change. Real FatFS, real flash_fs, emulated chip.
#include <cstdio>
#include <cstring>
#include <string>
#include "ff.h"
#include "diskio.h"
#include "flash_sim.h"
extern "C" {
#include "flash_fs.h"
}
#include "file_source.hpp"
#include "ini_move.hpp"
#include "ff_full.hpp"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

extern "C" {
DSTATUS disk_status(BYTE) { return 0; }
DSTATUS disk_initialize(BYTE) { return 0; }
DWORD get_fattime(void) { return (DWORD)(46u << 25 | 12u << 21 | 27u << 16); }
DRESULT disk_read(BYTE, BYTE* b, LBA_t s, UINT n) { for (UINT i = 0; i < n; i++) flash_fs_read_FAT_sector((uint16_t)(s + i), b + i * 512); return RES_OK; }
DRESULT disk_write(BYTE, const BYTE* b, LBA_t s, UINT n) {
    for (UINT i = 0; i < n; i++)
        if (!flash_fs_write_FAT_sector((uint16_t)(s + i), b + i * 512) || !flash_fs_verify_FAT_sector((uint16_t)(s + i), b + i * 512)) return RES_ERROR;
    return RES_OK;
}
DRESULT disk_ioctl(BYTE, BYTE c, void* p) {
    switch (c) {
    case CTRL_SYNC: flash_fs_sync(); return RES_OK;
    case GET_SECTOR_COUNT: *(LBA_t*)p = flash_fs_num_fat_sectors(); return RES_OK;
    case GET_SECTOR_SIZE: *(WORD*)p = 512; return RES_OK;
    case GET_BLOCK_SIZE: *(DWORD*)p = 1; return RES_OK;
    case CTRL_TRIM: { const LBA_t* r = (const LBA_t*)p; flash_fs_trim_FAT_sectors((uint32_t)r[0], (uint32_t)(r[1] - r[0] + 1)); return RES_OK; }
    }
    return RES_PARERR;
}
}

// draft.cpp: Settings with unsaved changes
void draft_open(const char* path);
bool draft_set(const char* sec, const char* key, const char* val);
int draft_save();
bool draft_unsaved();

static FATFS g_fs;
static FIL g_f;
static FILINFO g_fno;
static uint32_t free_bytes() { DWORD n = 0; FATFS* fs; return f_getfree("flash:", &n, &fs) == FR_OK ? n * fs->csize * 512u : 0; }
static void put(const char* p, const std::string& s) { UINT w; f_open(&g_f, p, FA_CREATE_ALWAYS | FA_WRITE); f_write(&g_f, s.data(), (UINT)s.size(), &w); f_close(&g_f); }
static std::string get(const char* p) { static char b[8192]; UINT r = 0; if (f_open(&g_f, p, FA_READ) != FR_OK) return "(none)"; f_read(&g_f, b, sizeof b, &r); f_close(&g_f); return std::string(b, r); }
static uint32_t fsize_of(const char* p) { return f_stat(p, &g_fno) == FR_OK ? (uint32_t)g_fno.fsize : 0xFFFFFFFFu; }

int main() {
    static BYTE work[FF_MAX_SS * 4];
    MKFS_PARM fm = {FM_ANY | FM_SFD, 0, 0, 0, 0};
    flash_fs_create();
    CHECK(f_mkfs("flash:", &fm, work, sizeof work) == FR_OK, "mkfs");
    CHECK(f_mount(&g_fs, "flash:", 1) == FR_OK, "mount");
    const std::string ini = "; settings\r\n[menu]\r\nkey_a=One|@basic\r\nkey_b=Two|@explorer\r\n" + std::string(2000, ';') + "\r\n";
    put("flash:/mzpico.ini", ini);
    const uint32_t all = free_bytes();
    printf("free on a fresh volume: %u\n", all);

    // images that fit, fit only without the reserve, and do not fit at all
    { FileSource s("flash:/ok.img", 65536, 128); CHECK(s.valid() && s.size() == 65536, "64K fits (%u)", (unsigned)s.size()); }
    CHECK(fsize_of("flash:/ok.img") == 65536, "and is on the volume");
    uint32_t before = free_bytes(), prog = sim_programs;
    { FileSource s("flash:/tight.img", before - 4096, 128); CHECK(s.valid() && s.size() == 0, "all but 4K: refused, size %u", (unsigned)s.size()); }
    { FileSource s("flash:/huge.img", 1024 * 1024 * 2, 128); CHECK(s.valid() && s.size() == 0, "2M: refused, size %u", (unsigned)s.size()); }
    CHECK(free_bytes() == before, "the volume is as free as before (%u, was %u)", free_bytes(), before);
    CHECK(sim_programs - prog < 64, "and was not written full to find out (%u pages)", sim_programs - prog);
    { FileSource s("flash:/ok.img", before + 65536, 128); CHECK(s.valid() && s.size() == 65536, "an image that cannot grow keeps its size (%u)", (unsigned)s.size()); }
    CHECK(fsize_of("flash:/ok.img") == 65536 && free_bytes() == before, "file and free space too");
    { FileSource s("flash:/most.img", before - 20 * 1024, 128); CHECK(s.size() == before - 20 * 1024, "with the reserve kept it is made"); }
    printf("free after the largest image: %u\n", free_bytes());
    CHECK(ini_move::file(g_f, g_fno, "flash:/mzpico.ini", "menu", ini_move::SWAP, "key_a", "key_b", nullptr) == FR_OK, "a setting can still be saved");
    const std::string moved = get("flash:/mzpico.ini");
    CHECK(moved.find("key_b=Two|@explorer\r\nkey_a=One|@basic\r\n") != std::string::npos, "saved");

    // now full to the brim, by a file of the user's own
    { UINT w = 1; std::string z(512, 'z'); f_open(&g_f, "flash:/fill.bin", FA_CREATE_ALWAYS | FA_WRITE); while (f_write(&g_f, z.data(), 512, &w) == FR_OK && w == 512) {} f_close(&g_f); }
    CHECK(free_bytes() == 0, "0 KB free (%u)", free_bytes());
    const FRESULT r = ini_move::file(g_f, g_fno, "flash:/mzpico.ini", "menu", ini_move::SWAP, "key_a", "key_b", nullptr);
    CHECK((int)r == FF_FLASH_FULL, "a save says the volume is full, not a disk error: %d", (int)r);
    CHECK(get("flash:/mzpico.ini") == moved, "the ini is untouched");
    CHECK(f_stat("flash:/mzpico.ini.tmp", &g_fno) == FR_NO_FILE, "nothing left behind");
    // Settings: the changes are made in memory, only the save needs room
    draft_open("flash:/mzpico.ini");
    CHECK(draft_set("menu", "key_c", "Three|@basic") && draft_set("psg", "volume", "35"), "changes on a full volume");
    CHECK(draft_unsaved() && get("flash:/mzpico.ini") == moved, "in memory");
    CHECK(draft_save() == FF_FLASH_FULL, "the save says the volume is full");
    CHECK(draft_unsaved() && get("flash:/mzpico.ini") == moved && f_stat("flash:/mzpico.ini.tmp", &g_fno) == FR_NO_FILE, "nothing is lost, nothing left behind");
    CHECK(draft_save() == FF_FLASH_FULL && draft_unsaved(), "again");
    CHECK(f_rename("flash:/fill.bin", "flash:/fill2.bin") == FR_OK && f_open(&g_f, "flash:/fill2.bin", FA_WRITE | FA_READ) == FR_OK && f_lseek(&g_f, f_size(&g_f) - 8192) == FR_OK && f_truncate(&g_f) == FR_OK && f_close(&g_f) == FR_OK, "8 KB of room");
    CHECK(draft_save() == 0 && !draft_unsaved(), "saved");
    { const std::string s = get("flash:/mzpico.ini"); CHECK(s.find("\r\nkey_c=Three|@basic\r\n") != std::string::npos && s.find("[psg]\r\nvolume=35\r\n") != std::string::npos, "all of it"); }
    put("flash:/mzpico.ini", moved);
    f_rename("flash:/fill2.bin", "flash:/fill.bin");
    CHECK((int)ff_full("sd:/x") == FF_SD_FULL && (int)ff_full("flash:/x") == FF_FLASH_FULL, "per volume");
    CHECK(f_unlink("flash:/fill.bin") == FR_OK && ini_move::file(g_f, g_fno, "flash:/mzpico.ini", "menu", ini_move::SWAP, "key_a", "key_b", nullptr) == FR_OK, "room again: it saves");
    CHECK(get("flash:/mzpico.ini") == ini, "back to the first order");
    printf("flash_full: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
