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
// sd:/ is a RAM disk. A power cut: from the n-th sector write (either volume)
// on nothing arrives any more
enum { DEV_SD = 1 };                    // ffconf.h FF_VOLUME_STRS
static BYTE g_sd[1024][512];
static int g_cut = 0, g_writes = 0;
static bool cut() { return g_cut && ++g_writes >= g_cut; }
DRESULT disk_read(BYTE d, BYTE* b, LBA_t s, UINT n) { if (d == DEV_SD) { memcpy(b, g_sd[s], n * 512); return RES_OK; } for (UINT i = 0; i < n; i++) flash_fs_read_FAT_sector((uint16_t)(s + i), b + i * 512); return RES_OK; }
DRESULT disk_write(BYTE d, const BYTE* b, LBA_t s, UINT n) {
    for (UINT i = 0; i < n; i++)
        if (cut()) return RES_ERROR;
        else if (d == DEV_SD) memcpy(g_sd[s + i], b + i * 512, 512);
        else if (!flash_fs_write_FAT_sector((uint16_t)(s + i), b + i * 512) || !flash_fs_verify_FAT_sector((uint16_t)(s + i), b + i * 512)) return RES_ERROR;
    return RES_OK;
}
DRESULT disk_ioctl(BYTE d, BYTE c, void* p) {
    if (d == DEV_SD) { if (c == GET_SECTOR_COUNT) *(LBA_t*)p = 1024; else if (c == GET_SECTOR_SIZE) *(WORD*)p = 512; else if (c == GET_BLOCK_SIZE) *(DWORD*)p = 1; return RES_OK; }
    switch (c) {
    case CTRL_SYNC: if (g_cut && g_writes >= g_cut) return RES_ERROR; flash_fs_sync(); return RES_OK;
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
bool draft_config(const char* key);
void draft_close();
const char* draft_file();

static FATFS g_fs;
static FIL g_f;
static FILINFO g_fno;
static uint32_t free_bytes() { DWORD n = 0; FATFS* fs; return f_getfree("flash:", &n, &fs) == FR_OK ? n * fs->csize * 512u : 0; }
static void put(const char* p, const std::string& s) { UINT w; f_open(&g_f, p, FA_CREATE_ALWAYS | FA_WRITE); f_write(&g_f, s.data(), (UINT)s.size(), &w); f_close(&g_f); }
static std::string get(const char* p) { static char b[8192]; UINT r = 0; if (f_open(&g_f, p, FA_READ) != FR_OK) return "(none)"; f_read(&g_f, b, sizeof b, &r); f_close(&g_f); return std::string(b, r); }
static uint32_t fsize_of(const char* p) { return f_stat(p, &g_fno) == FR_OK ? (uint32_t)g_fno.fsize : 0xFFFFFFFFu; }

// ----- Setup's Save with mzpico.bak, and its place (issue #59)
static FATFS g_sdfs;
static bool there(const char* p) { return f_stat(p, &g_fno) == FR_OK; }
static void leave_free(unsigned clusters) {
    f_unlink("flash:/fill.bin");
    UINT w = 1; std::string z(512, 'z');
    f_open(&g_f, "flash:/fill.bin", FA_CREATE_ALWAYS | FA_WRITE);
    while (f_write(&g_f, z.data(), 512, &w) == FR_OK && w == 512) {}
    if (clusters) { f_lseek(&g_f, f_size(&g_f) - clusters * 512u); f_truncate(&g_f); }
    f_close(&g_f);
}
static void config_saves() {
    static BYTE work[FF_MAX_SS * 4];
    MKFS_PARM fm = {FM_ANY | FM_SFD, 0, 0, 0, 0};
    CHECK(f_mkfs("sd:", &fm, work, sizeof work) == FR_OK && f_mount(&g_sdfs, "sd:", 1) == FR_OK, "a small card");
    const std::string A = "[menu]\r\nkey_a=One|@basic\r\n" + std::string(1200, ';') + "\r\n[psg]\r\nvolume=30\r\n", OLD = "[menu]\r\nkey_z=Old|@basic\r\n" + std::string(1200, '#') + "\r\n";
    const char *const FI = "flash:/mzpico.ini", *const FB = "flash:/mzpico.bak", *const SI = "sd:/mzpico.ini", *const SB = "sd:/mzpico.bak";
    const std::string N = "(none)";
    const auto start = [&](const char* used, const std::string& si, const std::string& sb, const std::string& fi, const std::string& fb) {
        draft_close();
        const std::pair<const char*, const std::string*> all[] = {{SI, &si}, {SB, &sb}, {FI, &fi}, {FB, &fb}};
        for (const char* t : {"sd:/mzpico.ini.tmp", "flash:/mzpico.ini.tmp"}) f_unlink(t);
        for (auto& e : all) if (*e.second == N) f_unlink(e.first); else put(e.first, *e.second);
        draft_open(used);
    };
    // full and nearly full: 0..8 free clusters of 512 bytes, the new ini takes 3
    for (unsigned k = 0; k <= 8; k++) {
        for (int bak = 0; bak < 3; bak++) {       // no backup, one as large, one too small to help
            f_unlink("flash:/fill.bin");
            start(FI, N, N, A, bak == 0 ? N : bak == 1 ? OLD : std::string("[x]\r\n"));
            leave_free(k);
            CHECK(free_bytes() == k * 512u, "%u clusters free (%u)", k, free_bytes());
            CHECK(draft_set("psg", "volume", "35"), "a change");
            const unsigned room = k + (bak == 0 ? 0 : bak == 1 ? 3 : 1);
            const int r = draft_save();
            if (room >= 3) CHECK(r == 0 && !draft_unsaved() && get(FI).find("volume=35") != std::string::npos && get(FB) == A, "%u free, backup %d: saved, the old one is the backup (%d)", k, bak, r);
            else CHECK(r == FF_FLASH_FULL && draft_unsaved() && get(FI) == A && get(FB) == (bak == 0 ? N : bak == 1 ? OLD : "[x]\r\n"), "%u free, backup %d: full, everything as it was (%d)", k, bak, r);
            CHECK(!there("flash:/mzpico.ini.tmp"), "no .tmp");
            if (r) { f_unlink("flash:/fill.bin"); CHECK(draft_save() == 0 && get(FB) == A, "room made: it saves"); }
            else for (int again = 0; again < 3; again++) CHECK(draft_set("psg", "volume", again & 1 ? "35" : "36") && draft_save() == 0, "and again, %u free", k);
        }
    }
    // moving to a full flash:/: nothing happens to the one on sd:/
    f_unlink("flash:/fill.bin"); start(SI, A, N, N, N); leave_free(1);
    CHECK(draft_config("place") && draft_save() == FF_FLASH_FULL && get(SI) == A && !there(FI) && !strcmp(draft_file(), SI) && draft_unsaved(), "to a full flash:/: refused, sd:/ stays");
    f_unlink("flash:/fill.bin");
    CHECK(draft_save() == 0 && get(FI) == A && get(SB) == A && !there(SI) && !strcmp(draft_file(), FI), "with room: moved");
    CHECK(draft_config("place") && draft_save() == 0 && get(SI) == A && get(FI) == A && !strcmp(draft_file(), SI), "and back");
    CHECK(draft_config("default") && draft_save() == 0 && get(SI).find("; MZPico default") == 0 && get(SB) == A && draft_config("previous") && draft_save() == 0 && get(SI) == A, "defaults, and the previous ones again");

    // the power goes at every sector write of a save: after the restart a
    // complete ini is there, as .ini or as .bak
    const struct { const char* name; bool sd, move; } ways[] = {{"on flash:/", false, false}, {"on sd:/", true, false}, {"sd:/ to flash:/", true, true}, {"flash:/ to sd:/", false, true}};
    for (const auto& w : ways) {
        int n = 1, only_bak = 0;
        for (; n < 400; n++) {
            start(w.sd ? SI : FI, w.sd ? A : N, w.sd ? OLD : N, w.sd ? N : A, w.sd ? N : OLD);
            if (w.move) draft_config("place");
            draft_set("psg", "volume", "35");
            g_writes = 0; g_cut = n;
            const int r = draft_save();
            const bool gone = g_writes >= n;
            g_cut = 0;
            f_mount(nullptr, "flash:", 0); f_mount(nullptr, "sd:", 0);
            CHECK(flash_fs_mount() == 0 && f_mount(&g_fs, "flash:", 1) == FR_OK && f_mount(&g_sdfs, "sd:", 1) == FR_OK, "%s, write %d: both volumes mount", w.name, n);
            const std::string ini = there(SI) ? get(SI) : get(FI), bak = get(w.sd ? SB : FB);
            const auto whole = [&](const std::string& t) { return t == A || (t.size() == A.size() && t.find("volume=35") != std::string::npos && t.find("key_a") != std::string::npos); };
            if (!whole(ini)) only_bak++;
            CHECK(whole(ini) || (ini == N && bak == A), "%s, power gone at write %d: ini %zu bytes, .bak %zu", w.name, n, ini.size(), bak.size());
            if (!gone) { CHECK(r == 0 && ini.find("volume=35") != std::string::npos, "%s: saved", w.name); break; }
        }
        CHECK(n > 5 && n < 400, "%s: %d writes", w.name, n);
        printf("%s: the power cut at each of %d sector writes; %d times only the .bak was whole\n", w.name, n - 1, only_bak);
        if (w.move) CHECK(only_bak == 0, "%s: an .ini is always there", w.name);
    }
    draft_close();
}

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
    f_unlink("flash:/ok.img"); f_unlink("flash:/most.img");
    config_saves();
    printf("flash_full: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
