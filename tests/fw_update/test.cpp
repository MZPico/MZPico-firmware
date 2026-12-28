// See run.sh. The emulated card runs v0.8.0 of a Deluxe 2M; images for it and
// for other boards are made up here.
#include "fw_session.hpp"
#include "fw_image.hpp"
#include "fw_install.h"
#include "ff.h"
#include "diskio.h"
#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

using std::string; using std::vector;
typedef vector<uint8_t> Bytes;
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// ---- the SD card: 512-byte blocks, both volumes of ffconf.h on it ----
static Bytes sd(80 << 20);
static int sd_fail_at = -1, sd_reads;          // the installer's n-th read fails
static bool sd_dead;                           // ... and every later one
static int sd_fault;                           // FatFS reads fail
extern "C" {
DSTATUS disk_status(BYTE) { return 0; }
DSTATUS disk_initialize(BYTE) { return 0; }
DRESULT disk_read(BYTE, BYTE* b, LBA_t s, UINT n) { if (sd_fault) return RES_ERROR; memcpy(b, &sd[s * 512], n * 512); return RES_OK; }
DRESULT disk_write(BYTE, const BYTE* b, LBA_t s, UINT n) { memcpy(&sd[s * 512], b, n * 512); return RES_OK; }
DRESULT disk_ioctl(BYTE, BYTE c, void* p) {
    if (c == GET_SECTOR_COUNT) *(LBA_t*)p = sd.size() / 512;
    if (c == GET_SECTOR_SIZE) *(WORD*)p = 512;
    if (c == GET_BLOCK_SIZE) *(DWORD*)p = 1;
    return RES_OK;
}
DWORD get_fattime(void) { return (DWORD)(2026 - 1980) << 25 | 12 << 21 | 28 << 16; }
}

// ---- the flash chip and the power ----
constexpr uint32_t CHIP = 2u << 20, FS = 0xE0000;
static Bytes chip(CHIP);
static jmp_buf power;
static long op, cut = -1;                      // the operation the power fails in
static int cut_part;                           // how much of it is done: 0 nothing, 1 half, 2 all
static bool bad_erase;
static int flaky;                              // every n-th page program leaves a wrong byte
static long programs;

static bool dies() { return op++ == cut; }
extern "C" bool fwup_hw_read(uint32_t lba, uint8_t* b) {
    const int n = sd_reads++;
    if (n == sd_fail_at || (sd_dead && sd_fail_at >= 0 && n > sd_fail_at) || (size_t)lba * 512 + 512 > sd.size()) return false;
    if (dies()) longjmp(power, 1);
    memcpy(b, &sd[(size_t)lba * 512], 512);
    return true;
}
extern "C" void fwup_hw_erase(uint32_t off, uint32_t len) {
    if (off % 4096 || len % 4096 || !len || off + len > FS) { bad_erase = true; return; }
    for (uint32_t s = off; s < off + len; s += 4096) {
        const bool d = dies();
        if (d && cut_part == 0) longjmp(power, 1);
        // cut half-way: the bytes are anything
        if (d && cut_part == 1) { for (int i = 0; i < 4096; i++) chip[s + i] |= (uint8_t)rand(); longjmp(power, 1); }
        memset(&chip[s], 0xFF, 4096);
        if (d) longjmp(power, 1);
    }
}
extern "C" void fwup_hw_program(uint32_t off, const uint8_t* p, uint32_t len) {
    if (off % 256 || len % 256 || !len || off + len > FS) { bad_erase = true; return; }
    for (uint32_t s = 0; s < len; s += 256) {
        const bool d = dies();
        if (d && cut_part == 0) longjmp(power, 1);
        for (int i = 0; i < (d && cut_part == 1 ? 128 : 256); i++) chip[off + s + i] &= p[s + i];
        if (flaky && ++programs % flaky == 0) chip[off + s + 7] &= 0x0F;
        if (d) longjmp(power, 1);
    }
}
extern "C" const uint8_t* fwup_hw_flash(void) { return chip.data(); }

// ---- images ----
static uint32_t boot2_crc(const uint8_t* p) {
    uint32_t c = ~0u;
    for (int k = 0; k < 252; k++) { c ^= (uint32_t)p[k] << 24; for (int i = 0; i < 8; i++) c = c >> 31 ? c << 1 ^ 0x04C11DB7 : c << 1; }
    return c;
}
static void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }

static FwMark other(const char* version) { FwMark m = fw_mark; strcpy(m.version, version); return m; }

static Bytes image(uint32_t pages, const FwMark* mark, unsigned seed, bool boots = true) {
    Bytes b(pages * 256);
    srand(seed);
    for (auto& c : b) c = (uint8_t)rand();
    put32(&b[252], boot2_crc(&b[0]) ^ (boots ? 0 : 1));
    put32(&b[256], 0x20042000); put32(&b[260], 0x100001f7);
    if (mark) memcpy(&b[(pages / 2) * 256], mark, sizeof(*mark));
    return b;
}
static Bytes uf2(const Bytes& img) {
    const uint32_t n = (uint32_t)img.size() / 256;
    Bytes u(n * 512);
    for (uint32_t i = 0; i < n; i++) {
        uint8_t* b = &u[i * 512];
        put32(b, 0x0A324655); put32(b + 4, 0x9E5D5157); put32(b + 8, 0x2000); put32(b + 12, 0x10000000 + i * 256);
        put32(b + 16, 256); put32(b + 20, i); put32(b + 24, n); put32(b + 28, 0xE48BFF56);
        memcpy(b + 32, &img[i * 256], 256);
        put32(b + 508, 0x0AB16F30);
    }
    return u;
}
static bool boots(const Bytes& c) { uint32_t v; memcpy(&v, &c[252], 4); return v == boot2_crc(&c[0]); }

static void put_file(const char* path, const Bytes& d) {
    FIL f; UINT n;
    if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) || f_write(&f, d.data(), (UINT)d.size(), &n) || n != d.size() || f_close(&f)) { printf("cannot write %s\n", path); exit(2); }
}
static bool check(const char* path) {
    fwup::Session& s = fwup::session;
    if (!s.open(path)) return false;
    int calls = 0;
    while (s.state() == fwup::CHECKING && calls++ < 100000) s.step();
    return s.state() == fwup::READY;
}
static void refused(const char* what, const Bytes& u, const char* why) {
    put_file("sd:/x.uf2", u);
    const bool ok = check("sd:/x.uf2");
    CHECK(!ok, "%s: accepted", what);
    CHECK(ok || !strcmp(fwup::session.why(), why), "%s: \"%s\", not \"%s\"", what, fwup::session.why(), why);
    CHECK(!fwup::session.job() && !fwup::session.path()[0], "%s: something is left", what);
}

static void format(FATFS* fs, unsigned cluster, BYTE type) {
    static BYTE work[4096];
    MKFS_PARM o = { type, 1, 0, 0, cluster };
    f_mount(nullptr, "sd:", 0);
    FRESULT r = f_mkfs("sd:", &o, work, sizeof work);
    if (!r) r = f_mount(fs, "sd:", 1);
    if (r) { printf("mkfs, cluster %u type %d: %d\n", cluster, type, r); exit(2); }
}

static Bytes old_flash() {                     // the old firmware, and flash:/ behind it
    Bytes c(CHIP);
    srand(99);
    for (auto& b : c) b = (uint8_t)rand();
    const Bytes o = image(2000, &fw_mark, 5);
    memcpy(&c[0], o.data(), o.size());
    return c;
}

// The checked file into the chip; then the chip holds it, and flash:/ is as it was
static void install_ok(const char* what, const Bytes& img) {
    const Bytes before = old_flash();
    chip = before; op = 0; cut = -1; sd_reads = 0; sd_fail_at = -1; bad_erase = false;
    const fwup_result r = fwup_install(fwup::session.job());
    CHECK(r == FWUP_DONE, "%s: result %d", what, r);
    CHECK(!memcmp(&chip[0], img.data(), img.size()), "%s: the flash holds something else", what);
    CHECK(!memcmp(&chip[FS], &before[FS], CHIP - FS), "%s: flash:/ was touched", what);
    CHECK(!bad_erase && boots(chip), "%s: a bad flash operation, or it does not boot", what);
}

int main(int argc, char** argv) {
    static FATFS fs;
    const FwMark nw = other("v0.9.0");

    // files of real builds: only the variant differs from this card's own
    for (int i = 1; i < argc; i++) {
        std::ifstream f(argv[i], std::ios::binary);
        Bytes u((std::istreambuf_iterator<char>(f)), {});
        fwimg::Checker c;
        fwimg::Err e = c.begin(fw_mark, (uint32_t)u.size());
        for (size_t o = 0; !e && o + 512 <= u.size(); o += 512) e = c.block(&u[o]);
        if (!e) e = c.finish();
        printf("%-44s %s %s\n", strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i], e ? fwimg::text(e) : "accepted", c.version());
    }

    for (int e = 1; e < fwimg::ERR_COUNT; e++) CHECK(fwimg::text(e)[0] && strlen(fwimg::text(e)) <= 28, "error %d: its text", e);
    CHECK(fwimg::crc32(0, (const uint8_t*)"123456789", 9) == 0xCBF43926, "crc32");

    format(&fs, 4096, FM_FAT32 | FM_FAT);
    const Bytes img = image(2141, &nw, 1), u = uf2(img);
    put_file("sd:/good.uf2", u);
    CHECK(check("sd:/good.uf2"), "a good file: %s", fwup::session.why());
    if (!fwup::session.job()) return 1;
    CHECK(!strcmp(fwup::session.version(), "v0.9.0"), "version %s", fwup::session.version());
    CHECK(fwup::session.job()->crc == fwimg::crc32(0, img.data(), (uint32_t)img.size()), "the checksum");
    install_ok("a good file", img);

    // ---- refused files ----
    {
        Bytes x = u;
        x.resize(x.size() - 512);                refused("the last block missing", x, "The file is damaged");
        x = u; x.resize(x.size() - 100);         refused("cut in a block", x, "The file is damaged");
        x = u; x.resize(300);                    refused("300 bytes", x, "Not a UF2 file");
        x = u; x[512 + 32 + 4] &= 0xFE;           refused("a start address without the Thumb bit", x, "The file is damaged");
        x = Bytes(5000, 'a');                    refused("a text", x, "Not a UF2 file");
        x.clear();                               refused("an empty file", x, "Not a UF2 file");
        x = u; std::swap_ranges(x.begin() + 512 * 70, x.begin() + 512 * 71, x.begin() + 512 * 71);
                                                 refused("two blocks swapped", x, "The file is damaged");
        x = u; std::copy(x.begin() + 512 * 9, x.begin() + 512 * 10, x.begin() + 512 * 10);
                                                 refused("a block twice", x, "The file is damaged");
        x = u; x.erase(x.begin() + 512 * 900, x.begin() + 512 * 901);
                                                 refused("a block missing", x, "The file is damaged");
        x = u; memset(&x[512 * 2000], 0, 512);   refused("a block of zeros", x, "The file is damaged");
        x = u; x.insert(x.end(), 512, 0);        refused("a block too much", x, "The file is damaged");
        x = u; for (size_t o = 28; o < x.size(); o += 512) put32(&x[o], 0xE48BFF59);
                                                 refused("for an RP2350", x, "Not for this kind of Pico");
        x = u; for (size_t o = 0; o < x.size(); o += 512) put32(&x[o + 12], 0x10010000 + (uint32_t)(o / 2));
                                                 refused("not from the start of the flash", x, "Not for this kind of Pico");
        refused("a second stage the boot ROM refuses", uf2(image(2141, &nw, 1, false)), "The file is damaged");
        refused("larger than the firmware's room", uf2(image(FS / 256 + 1, &nw, 1)), "Too big for this board");
        refused("no record (the formatter)", uf2(image(430, nullptr, 2)), "No MZPico firmware (or old)");
        FwMark m = nw; m.board = 1;              refused("Frugal", uf2(image(2000, &m, 3)), "For the other MZPico board");
        m = nw; m.flash_mb = 16;                 refused("16M", uf2(image(2000, &m, 3)), "For another flash size");
        m = nw; m.wifi = 1;                      refused("Pico W", uf2(image(2000, &m, 3)), "For a Pico W");
        m = nw; m.fs_base = 0x100000;            refused("another layout", uf2(image(2000, &m, 3)), "Other flash:/ layout: by USB");
        CHECK(!check("flash:/x.uf2") && !strcmp(fwup::session.why(), "Pick it from the SD card"), "flash:/");
        CHECK(!check("sd:/none.uf2") && !strcmp(fwup::session.why(), "The file does not open"), "no such file");
        sd_fault = 0;
        CHECK(fwup::session.open("sd:/good.uf2"), "open");
        fwup::session.step(); sd_fault = 1; fwup::session.step(); sd_fault = 0;
        CHECK(fwup::session.state() == fwup::IDLE && !strcmp(fwup::session.why(), "The SD card has an error"), "a read error: %s", fwup::session.why());
    }
    // the biggest that fits, and tiny ones around a sector
    for (uint32_t pages : { FS / 256, 17u, 16u, 32u, 33u, 5u }) {
        const Bytes i = image(pages, &nw, pages);
        put_file("sd:/size.uf2", uf2(i));
        CHECK(check("sd:/size.uf2"), "%u pages: %s", pages, fwup::session.why());
        if (fwup::session.job()) install_ok("a size", i);
    }

    // ---- a file in pieces, on every kind of volume ----
    struct { unsigned cluster; BYTE type; bool ok; } vols[] = {
        { 512, FM_FAT32, false }, { 1024, FM_FAT32, true }, { 4096, FM_FAT, false }, { 4096, FM_FAT, true }, { 32768, FM_FAT, true }, { 4096, FM_EXFAT, true }, { 32768, FM_EXFAT, true } };
    for (auto& v : vols) {
        format(&fs, v.cluster, v.type);
        // written in turns with another file: no two runs of it are neighbours
        FIL a, b; UINT n;
        f_open(&a, "sd:/frag.uf2", FA_WRITE | FA_CREATE_ALWAYS); f_open(&b, "sd:/other", FA_WRITE | FA_CREATE_ALWAYS);
        const size_t run = v.cluster <= 4096 ? (v.ok ? 8192 : v.cluster) : v.cluster;
        for (size_t o = 0; o < u.size(); o += run) {
            const UINT k = (UINT)std::min(run, u.size() - o);
            f_write(&a, &u[o], k, &n); f_write(&b, &u[0], (UINT)run, &n);
        }
        f_close(&a); f_close(&b);
        const bool ok = check("sd:/frag.uf2");
        CHECK(ok == v.ok, "cluster %u type %d: %s", v.cluster, v.type, ok ? "accepted" : fwup::session.why());
        if (!v.ok) CHECK(!strcmp(fwup::session.why(), "In too many pieces: copy it"), "%s", fwup::session.why());
        if (!ok) continue;
        CHECK(fwup::session.job()->extents > 20, "in one piece? %u", fwup::session.job()->extents);
        install_ok("in pieces", img);
    }

    // ---- what goes wrong before the flash is touched ----
    {
        format(&fs, 4096, FM_FAT32 | FM_FAT);
        const Bytes small = image(70, &nw, 8);
        put_file("sd:/s.uf2", uf2(small));
        CHECK(check("sd:/s.uf2"), "small: %s", fwup::session.why());
        fwup_job* j = fwup::session.job();
        const Bytes before = old_flash();
        for (int k : { 0, 35, 69 }) {
            chip = before; sd_reads = 0; sd_fail_at = k;
            CHECK(fwup_install(j) == FWUP_READ && chip == before, "a read error at %d", k);
        }
        sd_fail_at = -1;
        const Bytes keep = sd;
        sd[(size_t)j->ext[0].lba * 512 + 512 * 40 + 100] ^= 1;
        CHECK(fwup_install(j) == FWUP_CHANGED && chip == before, "a changed file");
        sd = keep;

        // a read error after the erase: no firmware, and no second stage the
        // boot ROM would start; three attempts are made
        chip = before; sd_reads = 0; sd_fail_at = 70 + 30;
        CHECK(fwup_install(j) == FWUP_DONE && !memcmp(&chip[0], small.data(), small.size()), "one read error while writing");
        // the SD card is gone for good: at the first block, in the middle, at the last one
        for (int k : { 70, 70 + 30, 70 + 69 }) {
            chip = before; sd_reads = 0; sd_fail_at = k; sd_dead = true;
            CHECK(fwup_install(j) == FWUP_LOST && !boots(chip) && !memcmp(&chip[FS], &before[FS], CHIP - FS), "the SD card fails for good at %d", k);
        }
        sd_fail_at = -1; sd_dead = false;

        // pages that do not program right the first time
        chip = before; flaky = 23;
        CHECK(fwup_install(j) == FWUP_DONE && !memcmp(&chip[0], small.data(), small.size()), "a flaky flash");
        chip = before; flaky = 1;
        CHECK(fwup_install(j) == FWUP_LOST && !boots(chip), "a dead flash must not boot");
        flaky = 0;

        // ---- the power fails: in every operation, before, in and after it ----
        chip = before; op = 0; cut = -1;
        fwup_install(j);
        const long ops = op;
        volatile long old_fw = 0, usb = 0, new_fw = 0;
        for (cut = 0; cut < ops; cut++) for (cut_part = 0; cut_part < 3; cut_part++) {
            chip = before; op = 0;
            if (!setjmp(power)) fwup_install(j);
            const bool is_old = !memcmp(&chip[0], &before[0], FS), is_new = !memcmp(&chip[0], small.data(), small.size());
            if (boots(chip)) { CHECK(is_old || is_new, "cut in operation %ld/%d: a broken firmware boots", cut, cut_part); if (is_old) old_fw = old_fw + 1; else new_fw = new_fw + 1; }
            else usb = usb + 1;
            CHECK(!memcmp(&chip[FS], &before[FS], CHIP - FS), "cut %ld: flash:/", cut);
        }
        printf("power cut %ld times: %ld old firmware, %ld USB mode, %ld new firmware\n", ops * 3, old_fw, usb, new_fw);
        CHECK(old_fw > 0 && usb > 0 && new_fw > 0, "the cuts missed something");
        CHECK(!bad_erase, "a bad flash operation");
    }
    fwup::session.drop();
    printf("fw_update: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
