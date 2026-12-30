// Host-side protocol harness for the Unicard-compatible device.
// Drives unicard.cpp through its port handlers exactly as the Z80 would and
// checks every status byte and data byte against the protocol as documented
// in mz800emu's unimgr.c (see docs/design/unicard-migration-plan.md).
#include "unicard.hpp"
#include "card_info.hpp"
#include "device.hpp"
#include "file.hpp"
#include "config.hpp"
#include "sharpmz_ascii.h"
#include "embedded_mzf.hpp"
#include "../../src/mzf_basic.hpp"   // the plain BASIC image, to compare with
#include "ini_check.hpp"
#include "default_ini.h"   // mzpico_default_ini[] (src/fatfs_disk.c)
#include "ini_move.hpp"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <fstream>
#include <algorithm>
#include <sys/stat.h>
#include <unistd.h>
#undef F_LOCK   // lockf() command in <unistd.h>; form::F_LOCK is ours

namespace rdpage { extern uint32_t rd_sim_ram_free; }   // setup_page_ramdisks_env.cpp: the heap the RAM disks page sees
namespace srpage { extern uint32_t sr_sim_ram_held; }   // setup_page_sram_env.cpp: the RAM copy the running SRAM card holds

FDCDevice* fdc = nullptr; QDDevice* qd = nullptr;
DEV_ENTRY devices[MAX_DEVICES]; uint8_t device_count = 0;
std::vector<std::pair<std::string, SectionConfig>> picoConfig;
std::string picoConfigPath;

// INICHECK: the build the checker believes it runs on (ini_check_env.cpp)
static IniCheckEnv g_chk_env;
void ini_check_env(IniCheckEnv& e) { e = g_chk_env; }

static UnicardDevice* dev;
static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void cmd(uint8_t c) { dev->getWriteMappings()[0].fn(dev, 0x50, c, 0); }
static void wr(uint8_t b) { dev->getWriteMappings()[1].fn(dev, 0x51, b, 0); }
static uint8_t rd() { uint8_t v = 0xEE; dev->getReadMappings()[1].fn(dev, 0x51, &v, 0); return v; }
static uint8_t st() { uint8_t v = 0xEE; dev->getReadMappings()[0].fn(dev, 0x50, &v, 0); return v; }
static void st4(uint8_t s[4]) { for (int i = 0; i < 4; i++) s[i] = st(); }
static void wstr(const char* s) { while (*s) wr((uint8_t)*s++); wr(0x0D); }
static std::string rstr() { std::string o; for (int i = 0; i < 300; i++) { uint8_t c = rd(); if (c == 0x0D) break; o += (char)c; } return o; }
static bool st_is(uint8_t a, uint8_t b, uint8_t c, uint8_t d, const char* what) {
    uint8_t s[4]; st4(s);
    bool ok = s[0] == a && s[1] == b && s[2] == c && s[3] == d;
    CHECK(ok, "%s: status %02x %02x %02x %02x, expected %02x %02x %02x %02x", what, s[0], s[1], s[2], s[3], a, b, c, d);
    return ok;
}
static void writefile(const std::string& p, const std::string& c) { std::ofstream f(p, std::ios::binary); f << c; }

int main() {
    std::string root = "/tmp/unicard_sim_root"; std::string fl = "/tmp/unicard_sim_flash";
    system(("rm -rf " + root + " " + fl + " && mkdir -p " + root + "/games " + root + "/sub/deep " + fl).c_str());
    writefile(root + "/hello.txt", "Hello, MZ-800!\n");
    writefile(root + "/games/LongFileName.mzf", std::string(300, 'x'));
    writefile(root + "/games/a.dsk", "dsk");
    writefile(fl + "/f.txt", "flash");
    ffstub_init(root.c_str(), fl.c_str());
    strcpy(devices[0].name, "sd"); strcpy(devices[1].name, "flash"); device_count = 2;
    picoConfig.push_back({"menu", {{"key_b", "Basic|@basic"}, {"key_e", "Explorer|@explorer"}}});
    FDCDevice fdcdev; QDDevice qddev; fdc = &fdcdev; qd = &qddev;

    dev = new UnicardDevice();
    dev->init();
    dev->readConfig(nullptr);

    // --- 1. detection: REVD as MZIX / uc.c do it
    cmd(uc::cmdSTORNO); cmd(uc::cmdREVD);
    st_is(0x02, 0x06, 0x04, 0x00, "REVD status");
    uint8_t r[4]; for (int i = 0; i < 4; i++) r[i] = rd();
    CHECK(r[2] == 0x4D, "REVD subtype 'M' (got %02x)", r[2]);
    st_is(0x00, 0x06, 0x00, 0x00, "after REVD output drained");
    // status pointer parks after 4 bytes, STSR rewinds, data access rewinds
    CHECK(st() == 0x00 && st() == 0x00, "parked status reads 0");
    cmd(uc::cmdSTSR); uint8_t s0 = st(); CHECK(s0 == 0x00, "STSR rewound (byte0=%02x)", s0);
    CHECK(st() == 0x06, "STSR keeps last cmd (REVD)");

    // --- 2. REV text, 0x0D terminated
    cmd(uc::cmdREV); { uint8_t s[4]; st4(s); CHECK(s[0] == 0x02 && s[1] == 0x05, "REV status %02x %02x", s[0], s[1]); }
    std::string rev = rstr(); CHECK(rev.rfind("MZPico", 0) == 0, "REV text '%s'", rev.c_str());
    st_is(0x00, 0x05, 0x00, 0x00, "after REV");

    // --- 3. GETCWD / CHDIR relative and absolute, volume switch
    cmd(uc::cmdGETCWD); CHECK(rstr() == "sd:/", "cwd is sd root");
    cmd(uc::cmdCHDIR); st_is(0x01, 0x21, 254, 0x00, "CHDIR waiting (BUSY, 254 free)"); wstr("games");
    st_is(0x00, 0x21, 0x00, 0x00, "CHDIR done");
    cmd(uc::cmdGETCWD); CHECK(rstr() == "sd:/games", "cwd after relative chdir");
    cmd(uc::cmdCHDIR); wstr(".."); cmd(uc::cmdGETCWD); CHECK(rstr() == "sd:/", "cwd after ..");
    cmd(uc::cmdCHDIR); wstr("flash:/"); cmd(uc::cmdGETCWD); CHECK(rstr() == "flash:/", "volume switch");
    cmd(uc::cmdCHDIR); wstr("nonexistent"); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errFATFS && s[3] == FR_NO_PATH, "CHDIR error %02x %02x %02x %02x", s[0], s[1], s[2], s[3]); }
    cmd(uc::cmdCHDIR); wstr("sd:/");

    // --- 4. READDIR binary records
    cmd(uc::cmdREADDIR); wstr("sd:/games");
    { uint8_t s[4]; st4(s); CHECK(s[0] == 0x04 && s[1] == 0x41 && s[2] == 55, "READDIR first record status %02x %02x %02x", s[0], s[1], s[2]); }
    int nrec = 0; bool sawLong = false, sawDsk = false, sawDotDot = false;
    for (;;) { cmd(uc::cmdSTSR); if (!(st() & 0x04)) break; uint8_t rec[55]; for (int i = 0; i < 55; i++) rec[i] = rd(); nrec++;
        std::string lfn((char*)rec + 23, rec[22]); std::string sfn((char*)rec + 9);
        if (lfn == "LongFileName.mzf") { sawLong = true; CHECK(rec[0] == 300 - 256 && rec[1] == 1, "size 300 LE"); CHECK(sfn == "LONGFI~1.MZF", "8.3 alias '%s'", sfn.c_str()); }
        if (lfn == "a.dsk") { sawDsk = true; CHECK(rec[8] == AM_ARC, "attrib"); }
        if (lfn == "..") { sawDotDot = true; CHECK(rec[8] & AM_DIR, ".. is a dir"); }
    }
    cmd(uc::cmdSTSR);
    CHECK(nrec == 3 && sawLong && sawDsk && sawDotDot, "READDIR .. + 2 records (got %d)", nrec);
    st_is(0x00, 0x41, 0x00, 0x00, "READDIR closed at end");
    // NEXT skips a record; root listing includes subdirs with AM_DIR
    cmd(uc::cmdREADDIR); wstr("sd:/"); int total = 0; while (st() & 0x04) { cmd(uc::cmdNEXT); total++; }
    CHECK(total == 3, "root has 3 entries via NEXT (got %d)", total);
    cmd(uc::cmdNEXT); { uint8_t s[4]; st4(s); CHECK(s[0] & 0x80, "NEXT with no dir open -> ERROR"); }

    // --- 5. FILELIST text
    cmd(uc::cmdFILELIST); wstr("sd:/sub");
    { std::string dd = rstr(), dds = rstr(); CHECK(dd == "../" && dds == "0", "FILELIST .. line '%s' '%s'", dd.c_str(), dds.c_str()); }
    { std::string name = rstr(), size = rstr(); CHECK(name == "deep/" && size == "0", "FILELIST dir line '%s' '%s'", name.c_str(), size.c_str()); }
    CHECK((st() & 0x04) == 0, "FILELIST ended");

    // --- 6. OPEN / getc / EOF / TELL / SIZE / SEEK
    cmd(uc::cmdOPEN); wr(FA_READ); wstr("hello.txt");
    st_is(0x08, 0x50, 0x00, 0x00, "OPEN read ok (READ_FILE)");
    cmd(uc::cmdSIZE); { uint8_t s[4]; st4(s); CHECK(s[0] == 0x0A && s[1] == 0x56 && s[2] == 4, "SIZE status %02x %02x %02x", s[0], s[1], s[2]); }
    CHECK(rd() == 15 && rd() == 0 && rd() == 0 && rd() == 0, "SIZE = 15");
    std::string text; for (int i = 0; i < 15; i++) text += (char)rd();
    CHECK(text == "Hello, MZ-800!\n", "getc stream '%s'", text.c_str());
    st_is(0x28, 0xF0, 0x00, 0x00, "EOF bit after last byte, last cmd INTGETC");
    CHECK(rd() == 0x00, "read past EOF returns 0");
    cmd(uc::cmdSEEK); wr(0); wr(7); wr(0); wr(0); wr(0); st_is(0x08, 0x51, 0x00, 0x00, "SEEK set");
    CHECK(rd() == 'M', "byte at 7");
    cmd(uc::cmdSEEK); wr(1); wr(2); wr(0); wr(0); wr(0); CHECK(rd() == '!', "SEEK from end 2");
    cmd(uc::cmdSEEK); wr(3); wr(3); wr(0); wr(0); wr(0); cmd(uc::cmdTELL); rd(); rd(); rd(); rd();
    cmd(uc::cmdSEEK); wr(2); wr(1); wr(0); wr(0); wr(0); cmd(uc::cmdTELL); { uint8_t t = rd(); rd(); rd(); rd(); CHECK(t == 12, "TELL after rel seeks = 12 (got %d)", t); }
    // a command with output takes priority over getc, then getc resumes
    cmd(uc::cmdREVD); rd(); rd(); rd(); rd(); CHECK(rd() == '0', "getc resumes after REVD output (pos 12)");
    cmd(uc::cmdCLOSE); st_is(0x00, 0x54, 0x00, 0x00, "CLOSE");

    // --- 7. write path: create, putc, SYNC, TRUNC, CLOSE, verify; STAT
    cmd(uc::cmdOPEN); wr(FA_WRITE | FA_CREATE_ALWAYS); wstr("sd:/out.txt");
    st_is(0x30, 0x50, 0x00, 0x00, "OPEN write (WRITE_FILE, empty file is at EOF)");
    for (char c : std::string("abcdef")) wr((uint8_t)c);
    st_is(0x30, 0xF1, 0x00, 0x00, "after putc: WRITE_FILE|EOF, INTPUTC");
    cmd(uc::cmdSEEK); wr(0); wr(4); wr(0); wr(0); wr(0); cmd(uc::cmdTRUNC); st_is(0x30, 0x52, 0x00, 0x00, "TRUNC at 4");
    cmd(uc::cmdCLOSE);
    { std::ifstream f(root + "/out.txt"); std::string c((std::istreambuf_iterator<char>(f)), {}); CHECK(c == "abcd", "file content '%s'", c.c_str()); }
    cmd(uc::cmdSTAT); wstr("out.txt"); { uint8_t s[4]; st4(s); CHECK(s[0] == 0x02 && s[2] == 55, "STAT output 55 bytes"); uint8_t rec[55]; for (int i = 0; i < 55; i++) rec[i] = rd(); CHECK(rec[0] == 4 && std::string((char*)rec + 23, rec[22]) == "out.txt", "STAT record"); }
    cmd(uc::cmdRENAME); wstr("out.txt"); wstr("sub/moved.txt"); st_is(0x00, 0x34, 0x00, 0x00, "RENAME");
    cmd(uc::cmdMKDIR); wstr("newdir"); st_is(0x00, 0x40, 0x00, 0x00, "MKDIR");
    cmd(uc::cmdUNLINK); wstr("newdir"); st_is(0x00, 0x31, 0x00, 0x00, "UNLINK dir");
    cmd(uc::cmdUNLINK); wstr("sub/moved.txt"); st_is(0x00, 0x31, 0x00, 0x00, "UNLINK file");
    cmd(uc::cmdUNLINK); wstr("gone"); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[3] == FR_NO_FILE, "UNLINK missing -> FatFS code"); }
    cmd(uc::cmdGETFREE); { uint8_t s[4]; st4(s); CHECK(s[0] == 0x02 && s[2] == 8, "GETFREE 8 bytes"); for (int i = 0; i < 8; i++) rd(); }
    cmd(uc::cmdCHMOD); wr(1); wr(1); wstr("hello.txt"); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errNOT_IMPLEMENTED, "CHMOD not implemented code"); }

    // --- 8. STORNO mid-parameters; overflow
    cmd(uc::cmdCHDIR); wr('g'); wr('a'); cmd(uc::cmdSTORNO); st_is(0x00, 0x04, 0x00, 0x00, "STORNO cancels BUSY");
    cmd(uc::cmdGETCWD); CHECK(rstr() == "sd:/", "cwd unchanged after STORNO");
    cmd(uc::cmdMKDIR); for (int i = 0; i < 254; i++) wr('a'); // 254 = the string buffer's capacity { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errOVERFLOW && !(s[0] & 0x01), "overflow -> ERROR, not BUSY (%02x %02x)", s[0], s[2]); }

    // --- 9. SHASCII: a lowercase name round-trips through the translator
    cmd(uc::cmdSHASCII); cmd(uc::cmdOPEN); wr(FA_READ); { const char* n = "hello.txt"; while (*n) wr(sharpmz_cnv_to((uint8_t)*n++)); wr(0x0D); }
    st_is(0x08, 0x50, 0x00, 0x00, "OPEN with SharpASCII name");
    cmd(uc::cmdCLOSE); cmd(uc::cmdGETCWD); { std::string c; for (int i = 0; i < 40; i++) { uint8_t b = rd(); if (b == 0x0D) break; c += (char)sharpmz_cnv_from(b); } CHECK(c == "sd:/", "GETCWD converted back '%s'", c.c_str()); }
    cmd(uc::cmdASCII);

    // --- 10. embedded pseudo-file, read exactly the way the Z80 loader does:
    //        128 header bytes, then the body length the header announces
    cmd(uc::cmdOPEN); wr(FA_READ); wstr("@menu"); st_is(0x08, 0x50, 0x00, 0x00, "OPEN @menu");
    { uint8_t hdr[128]; for (int i = 0; i < 128; i++) hdr[i] = rd();
      CHECK(hdr[0] == 0x01 && hdr[1] == 'M' && hdr[18] == 0x2c && hdr[19] == 0x01, "@menu header via loader sequence");
      uint16_t body = hdr[18] | (hdr[19] << 8);
      int got = 0; for (int i = 0; i < body; i++) { rd(); got++; }
      CHECK(got == 300, "body streamed (%d)", got);
      CHECK(st() & 0x20, "EOF after exactly header+body");
      CHECK(rd() == 0x00, "read past end returns 0"); }
    cmd(uc::cmdCLOSE);
    cmd(uc::cmdOPEN); wr(FA_READ); wstr("@menu");
    cmd(uc::cmdSIZE); { uint8_t a = rd(), b = rd(); rd(); rd(); CHECK((a | (b << 8)) == 428, "@menu SIZE 428"); }
    CHECK(rd() == 0x01 && rd() == 'M', "@menu first bytes after SIZE");
    cmd(uc::cmdSEEK); wr(1); wr(1); wr(0); wr(0); wr(0); rd(); CHECK(st() & 0x20, "@menu EOF after seek-from-end + read");
    cmd(uc::cmdOPEN); wr(FA_WRITE); wstr("@menu"); { uint8_t s[4]; st4(s); CHECK(s[0] & 0x80, "@menu not writable"); }
    cmd(uc::cmdOPEN); wr(FA_READ); wstr("@setup"); st_is(0x08, 0x50, 0x00, 0x00, "OPEN @setup");
    CHECK(rd() == 0x01 && rd() == 'S' && rd() == 'E', "@setup served");
    cmd(uc::cmdCLOSE);
    cmd(uc::cmdCLOSE);

    // --- 10b. the full 42 KB @basic image, byte-exact through the loader sequence
    cmd(uc::cmdOPEN); wr(FA_READ); wstr("@basic"); st_is(0x08, 0x50, 0x00, 0x00, "OPEN @basic");
    { uint8_t hdr[128]; for (int i = 0; i < 128; i++) hdr[i] = rd();
      uint32_t sz = hdr[18] | (hdr[19] << 8);
      CHECK(sz == sizeof(mzf_basic) - 128, "@basic header size %u matches the image", (unsigned)sz);
      bool ok = memcmp(hdr, mzf_basic, 128) == 0; size_t bad = 0;
      for (uint32_t i = 0; i < sz; i++) { uint8_t b = rd(); if (b != mzf_basic[128 + i]) { if (!bad) bad = 128 + i + 1; ok = false; } }
      CHECK(ok, "@basic body byte-exact (first mismatch at %zu)", bad);
      CHECK(st() & 0x20, "@basic EOF after exactly header+body"); }
    // the image is kept packed (#73): SEEK goes forward by skipping, back by
    // starting again; SIZE and EOF are those of the unpacked image
    { CHECK(emb_basic_packed && sizeof(emb_basic_data) < emb_basic_size, "@basic is kept packed (%u of %u bytes)", (unsigned)sizeof(emb_basic_data), (unsigned)emb_basic_size);
      cmd(uc::cmdSIZE); uint32_t n = rd(); n |= rd() << 8; n |= rd() << 16; rd();
      CHECK(n == sizeof(mzf_basic), "@basic SIZE is the unpacked size (%u)", (unsigned)n);
      static const uint32_t at[] = { 40000, 5, 127, 128, 20000, 19999, 0, 42224, 4096, 4095, 30000 };
      bool ok = true;
      for (uint32_t pos : at) {
          cmd(uc::cmdSEEK); wr(0); wr(pos & 0xff); wr(pos >> 8 & 0xff); wr(pos >> 16); wr(0);
          for (int k = 0; k < 3 && pos + k < sizeof(mzf_basic); k++) if (rd() != mzf_basic[pos + k]) ok = false;
      }
      CHECK(ok, "@basic: bytes after SEEK to 11 places, both directions");
      cmd(uc::cmdSEEK); wr(1); wr(0); wr(0); wr(0); wr(0); rd(); CHECK(st() & 0x20, "@basic EOF after seek to the end"); }
    cmd(uc::cmdCLOSE); st_is(0x00, 0x54, 0x00, 0x00, "CLOSE @basic");
    // a packed image closed half-way leaves nothing behind for the next file
    cmd(uc::cmdOPEN); wr(FA_READ); wstr("@setup"); for (int i = 0; i < 300; i++) rd();
    cmd(uc::cmdOPEN); wr(FA_READ); wstr("@menu");
    CHECK(rd() == 0x01 && rd() == 'M' && rd() == 'E', "@menu plain after a packed @setup");
    cmd(uc::cmdOPEN); wr(FA_READ); wstr("@setup");
    { bool ok = rd() == 0x01 && rd() == 'S'; for (int i = 2; i < 627; i++) rd(); ok = ok && !(st() & 0x20); rd();
      CHECK(ok && (st() & 0x20), "@setup: 628 unpacked bytes, then EOF"); }
    cmd(uc::cmdCLOSE);
    // IDLE (0xB4): "anything to do?" from a program waiting for a key. Two bytes
    // of output (the WiFi state, flags); an open file and the status of the
    // session are what they were - the menu and Setup send it between keys
    { cmd(uc::cmdOPEN); wr(FA_READ); wstr("@menu"); rd(); rd();
      cmd(uc::cmdX_IDLE); uint8_t s[4]; st4(s);
      CHECK((s[0] & 0x82) == 0x02 && s[1] == uc::cmdX_IDLE && s[2] == 2, "IDLE: two bytes of output (%02x %02x %02x)", s[0], s[1], s[2]);
      rd(); CHECK(rd() == 0, "IDLE: flags 0");
      CHECK(rd() == 'E', "IDLE leaves the open file where it was");
      for (int i = 0; i < 50; i++) { cmd(uc::cmdX_IDLE); rd(); rd(); }
      CHECK(rd() == 'N', "and so do fifty of them");
      cmd(uc::cmdCLOSE); }
    // SERVEDSUM: 16-bit sum of everything served since OPEN (loader verification)
    cmd(uc::cmdOPEN); wr(FA_READ); wstr("@menu");
    { uint16_t sum = 0; for (size_t i = 0; i < emb_menu_size; i++) sum += rd();
      cmd(uc::cmdX_SERVEDSUM); uint8_t s[4]; st4(s); CHECK((s[0] & 0x02) && s[2] == 2, "SERVEDSUM output 2 bytes (%02x %02x)", s[0], s[2]);
      uint16_t got = rd(); got |= rd() << 8; CHECK(got == sum, "SERVEDSUM %04x == %04x", got, sum); }
    cmd(uc::cmdCLOSE);

    // --- 11. FDDMOUNT drive 1 and eject, QD via id 5
    cmd(uc::cmdFDDMOUNT); wr(1); wstr("sd:/games/a.dsk"); st_is(0x00, 0x10, 0x00, 0x00, "FDDMOUNT");
    CHECK(fdcdev.mounted[1] == "sd:/games/a.dsk", "drive 2 mounted");
    cmd(uc::cmdFDDMOUNT); wr(1); wr(0x0D); CHECK(fdcdev.mounted[1].empty(), "drive 2 ejected");
    cmd(uc::cmdFDDMOUNT); wr(5); wstr("sd:/x.mzq"); CHECK(qddev.path == "sd:/x.mzq", "QD mounted via id 5");
    cmd(uc::cmdFDDMOUNT); wr(2); wstr("sd:/games/a.dsk");
    cmd(uc::cmdX_MOUNTS); { std::string m; for (int i = 0; i < 5; i++) { m += rstr(); m += "|"; } CHECK(m == "1:|2:|3:sd:/games/a.dsk|4:|Q:sd:/x.mzq|", "MOUNTS text '%s'", m.c_str()); }
    cmd(uc::cmdFDDMOUNT); wr(2); wr(0x0D);
    // no [fdc] / [qd] configured: FDDMOUNT answers NOT_IMPLEMENTED (code 1)
    { FDCDevice* f0 = fdc; QDDevice* q0 = qd; fdc = nullptr; qd = nullptr;
      cmd(uc::cmdFDDMOUNT); wr(0); wstr("sd:/games/a.dsk"); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errNOT_IMPLEMENTED, "FDDMOUNT without fdc -> NOT_IMPLEMENTED"); }
      cmd(uc::cmdFDDMOUNT); wr(5); wstr("sd:/x.mzq"); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errNOT_IMPLEMENTED, "FDDMOUNT without qd -> NOT_IMPLEMENTED"); }
      fdc = f0; qd = q0; }

    // --- SETCONFIG: in-memory config and the loaded ini rewritten in place
    picoConfigPath = "sd:/mzpico.ini";
    writefile(root + "/mzpico.ini", "; header\r\n[menu]\r\nkey_b=Basic|@basic\r\n\r\n[fdc]\r\nimage_disk1=x\r\n");
    auto slurp = [&]() { std::ifstream f(root + "/mzpico.ini", std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
    cmd(uc::cmdX_SETCONFIG); wstr("menu"); wstr("key_x"); wstr("Test|sd:/t.mzf"); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG add");
    CHECK(slurp() == "; header\r\n[menu]\r\nkey_b=Basic|@basic\r\nkey_x=Test|sd:/t.mzf\r\n\r\n[fdc]\r\nimage_disk1=x\r\n", "ini after add: '%s'", slurp().c_str());
    cmd(uc::cmdX_GETCONFIG); wstr("menu"); { int n = 0; while (st() & 0x04) { for (int i = 0; i < 80; i++) rd(); n++; } CHECK(n == 3, "GETCONFIG sees 3 menu keys (%d)", n); }
    cmd(uc::cmdX_SETCONFIG); wstr("menu"); wstr("key_b"); wstr("Basic2|@basic"); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG replace");
    CHECK(slurp().find("key_b=Basic2|@basic\r\nkey_x=") != std::string::npos, "ini after replace: '%s'", slurp().c_str());
    cmd(uc::cmdX_SETCONFIG); wstr("menu"); wstr("key_x"); wr(0x0D); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG delete");
    CHECK(slurp() == "; header\r\n[menu]\r\nkey_b=Basic2|@basic\r\n\r\n[fdc]\r\nimage_disk1=x\r\n", "ini after delete: '%s'", slurp().c_str());
    cmd(uc::cmdX_SETCONFIG); wstr("explorer"); wstr("start"); wstr("sd:/games"); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG new section");
    CHECK(slurp().find("[explorer]\r\nstart=sd:/games\r\n") != std::string::npos, "ini new section: '%s'", slurp().c_str());
    // duplicates: iniparser reads the LAST definition, so all later ones go
    writefile(root + "/mzpico.ini", "[cloud]\r\nwifi_password=a\r\nwifi_password=b\r\n");
    cmd(uc::cmdX_SETCONFIG); wstr("cloud"); wstr("wifi_password"); wr(0x0D); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG delete with a duplicate");
    CHECK(slurp() == "[cloud]\r\n", "every definition deleted: '%s'", slurp().c_str());
    writefile(root + "/mzpico.ini", "[cloud]\r\nwifi_ssid=a\r\nnet_port=80\r\nwifi_ssid=b\r\n");
    cmd(uc::cmdX_SETCONFIG); wstr("cloud"); wstr("wifi_ssid"); wstr("c"); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG replace with a duplicate");
    CHECK(slurp() == "[cloud]\r\nwifi_ssid=c\r\nnet_port=80\r\n", "one definition left: '%s'", slurp().c_str());
    // only exact keys go (a longer name is another key); [ cloud ] is cloud
    writefile(root + "/mzpico.ini", "[ cloud ]\r\nwifi_ssid=old\r\nwifi_ssid backup=keep\r\nwifi_ssid = dup\r\n");
    cmd(uc::cmdX_SETCONFIG); wstr("cloud"); wstr("wifi_ssid"); wstr("new"); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG exact key, blank-padded section");
    CHECK(slurp() == "[ cloud ]\r\nwifi_ssid=new\r\nwifi_ssid backup=keep\r\n", "exact key only: '%s'", slurp().c_str());
    // key "*" without a value removes the whole section, with the comment block above it
    writefile(root + "/mzpico.ini", "; top\r\n[menu]\r\nkey_b=x\r\n\r\n; SRAM card\r\n[sramdisk]\r\nimage=@menu\r\n; end note\r\n\r\n; Floppy\r\n[fdc]\r\nimage_disk1=a\r\n");
    cmd(uc::cmdX_SETCONFIG); wstr("sramdisk"); wstr("*"); wr(0x0D); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG delete section");
    CHECK(slurp() == "; top\r\n[menu]\r\nkey_b=x\r\n\r\n; end note\r\n\r\n; Floppy\r\n[fdc]\r\nimage_disk1=a\r\n", "section deleted: '%s'", slurp().c_str());
    cmd(uc::cmdX_SETCONFIG); wstr("fdc"); wstr("*"); wr(0x0D); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG delete last section");
    CHECK(slurp() == "; top\r\n[menu]\r\nkey_b=x\r\n\r\n; end note\r\n\r\n", "last section deleted: '%s'", slurp().c_str());
    // values are written as iniparser reads them back: quoted when needed
    writefile(root + "/mzpico.ini", "[cloud]\r\n");
    cmd(uc::cmdX_SETCONFIG); wstr("cloud"); wstr("wifi_password"); wstr("ab#cd1234"); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG quoted value");
    CHECK(slurp() == "[cloud]\r\nwifi_password=\"ab#cd1234\"\r\n", "quoted: '%s'", slurp().c_str());
    // deleting the LAST section keeps the comments after it (default ini templates)
    writefile(root + "/mzpico.ini", "[psg]\r\n;volume=20\r\n\r\n[ctc]\r\nvolume=20\r\n\r\n; ---- Optional ----\r\n;[cloud]\r\n");
    cmd(uc::cmdX_SETCONFIG); wstr("ctc"); wstr("*"); wr(0x0D); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG delete last section");
    CHECK(slurp() == "[psg]\r\n;volume=20\r\n\r\n; ---- Optional ----\r\n;[cloud]\r\n", "trailing comments kept: '%s'", slurp().c_str());
    // a last line without its newline: the appended key gets its own line
    writefile(root + "/mzpico.ini", "[cloud]\r\nnet_port=80");
    cmd(uc::cmdX_SETCONFIG); wstr("cloud"); wstr("wifi_password"); wstr("password1"); st_is(0x00, 0x99, 0x00, 0x00, "SETCONFIG append after an unterminated line");
    CHECK(slurp() == "[cloud]\r\nnet_port=80\r\nwifi_password=password1\r\n", "own line: '%s'", slurp().c_str());
    cmd(uc::cmdX_SETCONFIG); wstr("menu"); wstr("key_b"); wstr("Basic|@basic");   // restore for the tests below

    // --- COPY: local synchronous copy; cloud source refused without WiFi
    cmd(uc::cmdX_COPY); wstr("sd:/hello.txt"); wstr("flash:/hello2.txt"); st_is(0x00, 0x9A, 0x00, 0x00, "COPY local");
    { std::ifstream f(fl + "/hello2.txt", std::ios::binary); std::string c((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); CHECK(c == "Hello, MZ-800!\n", "copied content '%s'", c.c_str()); }
    cmd(uc::cmdX_COPY); wstr("sd:/nope.txt"); wstr("flash:/x"); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[3] == FR_NO_FILE, "COPY missing source"); }
    cmd(uc::cmdX_COPY); wstr("cloud:/a.mzf"); wstr("sd:/a.mzf"); { uint8_t s[4]; st4(s); CHECK(s[0] & 0x80, "COPY from cloud refused without WiFi"); }
    cmd(uc::cmdCHDIR); wstr("sd:/");   // clears the lingering FatFS code in status byte 3
    cmd(uc::cmdFDDMOUNT); wr(9); wstr("x"); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errBAD_PARAM, "bad device id"); }

    // --- 12. extensions
    cmd(uc::cmdX_LISTVOL); { std::string a = rstr(), b = rstr(); CHECK(a == "sd:" && b == "flash:", "LISTVOL '%s' '%s'", a.c_str(), b.c_str()); }
    cmd(uc::cmdX_GETCONFIG); wstr("menu"); { uint8_t s[4]; st4(s); CHECK(s[0] == 0x04 && s[2] == 80, "GETCONFIG record stream"); uint8_t rec[80]; for (int i = 0; i < 80; i++) rec[i] = rd(); CHECK(!strcmp((char*)rec, "key_b") && !strcmp((char*)rec + 16, "Basic|@basic"), "config record 1"); for (int i = 0; i < 80; i++) rd(); CHECK((st() & 0x04) == 0, "config stream ended"); }
    cmd(uc::cmdX_INFO); { uint8_t s[4]; st4(s); CHECK(s[2] == 16, "INFO 16 bytes"); for (int i = 0; i < 16; i++) rd(); }
    cmd(0x77); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[1] == 0x77 && s[2] == uc::errNOT_IMPLEMENTED, "unknown command"); }

    // --- 12b. SETSORT: explorer listing = "..", dirs, then files sorted, non-launchable dropped
    writefile(root + "/games/readme.txt", "no"); writefile(root + "/games/Zeta.mzf", "z"); writefile(root + "/games/beta.DSK", "b");
    system(("mkdir -p " + root + "/games/sub2 " + root + "/games/Alpha").c_str());
    cmd(uc::cmdX_SETSORT); wr(0x02); st_is(0x00, 0x96, 0x00, 0x00, "SETSORT (launchable filter)");
    cmd(uc::cmdREADDIR); wstr("sd:/games");
    { std::vector<std::string> names; for (;;) { cmd(uc::cmdSTSR); if (!(st() & 0x04)) break; uint8_t rec[55]; for (int i = 0; i < 55; i++) rec[i] = rd(); names.push_back(std::string((char*)rec + 23, rec[22])); }
      std::sort(names.begin(), names.end());
      std::vector<std::string> want = {"..", "Alpha", "LongFileName.mzf", "Zeta.mzf", "a.dsk", "beta.DSK", "sub2"};
      std::sort(want.begin(), want.end());
      CHECK(names == want, "filtered listing has %zu entries: %s", names.size(), [&]{ std::string o; for (auto& n : names) o += n + " "; return o; }().c_str()); }
    cmd(uc::cmdREADDIR); wstr("sd:/"); { int n = 0; bool dotdot = false; for (;;) { cmd(uc::cmdSTSR); if (!(st() & 0x04)) break; uint8_t rec[55]; for (int i = 0; i < 55; i++) rec[i] = rd(); if (std::string((char*)rec + 23, rec[22]) == "..") dotdot = true; n++; } CHECK(!dotdot && n == 2, "root listing has no .. and is filtered (n=%d)", n); }
    cmd(uc::cmdX_SETSORT); wr(0x00);
    cmd(uc::cmdREADDIR); wstr("sd:/games"); { int n = 0; for (;;) { cmd(uc::cmdSTSR); if (!(st() & 0x04)) break; cmd(uc::cmdNEXT); n++; } CHECK(n == 8, "unfiltered listing has .. + 7 (n=%d)", n); }

    // --- 12c. cloud paths without WiFi support: invalid drive, no state change
    cmd(uc::cmdREADDIR); wstr("cloud:/"); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[3] == FR_INVALID_DRIVE && !(s[0] & 0x40), "cloud READDIR without W"); }
    cmd(uc::cmdOPEN); wr(FA_READ); wstr("cloud:/x.mzf"); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[3] == FR_INVALID_DRIVE, "cloud OPEN without W"); }

    // --- 12d. WiFi without W: WIFISTATUS = state, IP, empty SSID; WIFISET refused
    cmd(uc::cmdX_WIFISTATUS); { uint8_t s[4]; st4(s); CHECK(s[2] == 6, "WIFISTATUS 6 bytes (%d)", s[2]); uint8_t b[6]; for (int i = 0; i < 6; i++) b[i] = rd(); CHECK(b[0] == (uint8_t)CloudWifiState::NOT_SUPPORTED && b[5] == 0, "WIFISTATUS state + empty SSID"); }
    cmd(uc::cmdX_WIFISCAN); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errNOT_IMPLEMENTED, "WIFISCAN without W"); }
    cmd(uc::cmdX_WIFISET); wstr("Net"); wstr("password1"); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errNOT_IMPLEMENTED, "WIFISET without W"); }

    // --- 12e. CARDINFO: fixed 64-byte record, layout version 1
    cmd(uc::cmdX_CARDINFO); { uint8_t s[4]; st4(s); CHECK(!(s[0] & 0x80) && s[2] == 64, "CARDINFO 64 bytes (%d)", s[2]); uint8_t b[64]; for (int i = 0; i < 64; i++) b[i] = rd(); CHECK(b[0] == 3 && b[3] == 1, "CARDINFO layout 3, ini on sd"); }
    // Unicard RTC (mz800emu unimgr): SETD day/month/year-1980, SETT h/m/s, GET returns them
    cmd(uc::cmdRTCSETD); wr(20); wr(12); wr(46); st_is(0x00, uc::cmdRTCSETD, 0x00, 0x00, "RTCSETD");
    cmd(uc::cmdRTCSETT); wr(22); wr(41); wr(7); st_is(0x00, uc::cmdRTCSETT, 0x00, 0x00, "RTCSETT");
    cmd(uc::cmdRTCGETD); { uint8_t s[4]; st4(s); uint8_t d0 = rd(), d1 = rd(), d2 = rd(); CHECK(s[2] == 3 && d0 == 20 && d1 == 12 && d2 == 46, "RTCGETD %d.%d.%d", d0, d1, d2); }
    cmd(uc::cmdRTCGETT); { uint8_t s[4]; st4(s); uint8_t t0 = rd(), t1 = rd(), t2 = rd(); CHECK(s[2] == 3 && t0 == 22 && t1 == 41 && t2 == 7, "RTCGETT %d:%d:%d", t0, t1, t2); }
    // refused sets (no 30 February 2026, no 25:00) leave the clock as it was
    cmd(uc::cmdRTCSETD); wr(30); wr(2); wr(46); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errBAD_PARAM, "RTCSETD 30.2.2026 refused"); }
    cmd(uc::cmdRTCSETD); wr(29); wr(2); wr(47); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errBAD_PARAM, "RTCSETD 29.2.2027 refused"); }
    cmd(uc::cmdRTCSETT); wr(25); wr(0); wr(0); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errBAD_PARAM, "RTCSETT 25:00 refused"); }
    cmd(uc::cmdRTCGETD); { uint8_t s[4]; st4(s); uint8_t d0 = rd(), d1 = rd(), d2 = rd(); CHECK(d0 == 20 && d1 == 12 && d2 == 46, "date kept after refusals (%d.%d.%d)", d0, d1, d2); }
    cmd(uc::cmdRTCSETD); wr(29); wr(2); wr(48); st_is(0x00, uc::cmdRTCSETD, 0x00, 0x00, "RTCSETD 29.2.2028 (leap year)");
    cmd(uc::cmdRTCGETT); { uint8_t s[4]; st4(s); uint8_t t0 = rd(), t1 = rd(); CHECK(t0 == 22 && t1 == 41, "a date alone keeps the time (%d:%d)", t0, t1); }
    // --- 12f. RESTART flushes and reboots (stubbed)
    cmd(uc::cmdX_RESTART); CHECK(g_restarts == 0, "RESTART waits for its status read");
    st_is(0x00, uc::cmdX_RESTART, 0x00, 0x00, "RESTART answered"); CHECK(g_restarts == 1, "RESTART starts after the 4th status byte");
    cmd(uc::cmdX_RESTART); cmd(uc::cmdSTSR); st(); st(); cmd(uc::cmdX_INFO); CHECK(g_restarts == 1, "another command cancels an unread RESTART");

    // --- 12g. INI 0x9F: catalog (modes 0/1) and the loaded ini (modes 2/3)
    {
      auto ini_stream = [&](uint8_t mode, const char* arg) {
        std::vector<std::vector<uint8_t>> recs;
        cmd(uc::cmdX_INI); wr(mode); wstr(arg);
        for (int guard = 0; guard < 200; guard++) {
          cmd(uc::cmdSTSR); if (!(st() & 0x04)) break;
          std::vector<uint8_t> r(112); for (int i = 0; i < 112; i++) r[i] = rd(); recs.push_back(r);
        }
        return recs;
      };
      auto str = [](const std::vector<uint8_t>& r, int off, int n) { return std::string((const char*)r.data() + off, strnlen((const char*)r.data() + off, n)); };
      auto types = ini_stream(0, "");
      std::string tl; for (auto& r : types) tl += str(r, 0, 12) + " ";
      CHECK(tl == "sramdisk fdc qd pico_rd pico_mgr clock menu ", "INI types (frugal, no W): '%s'", tl.c_str());
      auto fk = ini_stream(1, "fdc");
      CHECK(fk.size() == 17 && str(fk[0], 0, 20) == "image_disk1" && fk[0][20] == 4 && str(fk.back(), 0, 20) == "write_ports", "INI fdc catalog: %zu keys", fk.size());
      auto ck = ini_stream(1, "ctc");
      CHECK(ck.size() == 3 && str(ck[2], 0, 20) == "enabled", "INI ctc catalog: volume, pan, enabled (%zu)", ck.size());
      auto rk = ini_stream(1, "ramdisk");
      { bool learn = false; for (auto& r : rk) if (str(r, 0, 20) == "learn") learn = str(r, 45, 24) == "auto|true|false|frozen" && r[20] == 3; CHECK(learn, "INI ramdisk catalog has the cow learn choice"); }
      { auto& v = rk[1]; uint32_t mx = v[25] | v[26] << 8 | v[27] << 16 | (uint32_t)v[28] << 24; (void)mx; CHECK(str(v, 0, 20) == "size" && v[20] == 0 && str(v, 29, 16) == "65536", "INI ramdisk size: text (K/M accepted), default"); }
      writefile(root + "/mzpico.ini", "; c\r\n[sramdisk]\r\nimage=@menu\r\n[ fdc ]\r\nimage_disk1 = sd:/a.dsk ; note\r\nenabled=false\r\n[cloud]\r\nwifi_password=\"a;b\\\"c\"\r\nnet_relay=\"a;b\\\"c\"\r\n[fdc]\r\nimage_disk1=sd:/b.dsk\r\n[foo2]\r\nx=1");
      auto secs = ini_stream(2, "");
      std::string sl; for (auto& r : secs) sl += str(r, 0, 32) + "/" + str(r, 32, 12) + "/" + std::to_string(r[44]) + " ";
      CHECK(sl == "sramdisk/sramdisk/3 fdc/fdc/7 cloud/cloud/1 foo2/foo/0 ", "INI sections: '%s'", sl.c_str());
      auto fdcv = ini_stream(3, "FDC");
      CHECK(fdcv.size() == 2 && str(fdcv[0], 0, 32) == "image_disk1" && str(fdcv[0], 32, 80) == "sd:/b.dsk" && str(fdcv[1], 32, 80) == "false", "INI fdc keys: last definition, comment cut");
      auto cl = ini_stream(3, "cloud");
      CHECK(cl.size() == 2 && str(cl[0], 32, 80) == "********", "INI [cloud]: the password is masked on every board: '%s'", cl.empty() ? "" : str(cl[0], 32, 80).c_str());
      CHECK(cl.size() == 2 && str(cl[1], 32, 80) == "a;b\"c", "INI quoted value: '%s'", cl.size() < 2 ? "" : str(cl[1], 32, 80).c_str());
      CHECK(ini_stream(3, "nosuch").empty(), "INI unknown section: no keys");
      // enabled= as iniparser_getboolean reads it at boot: the first character
      writefile(root + "/mzpico.ini", "[fdc]\r\nenabled=off\r\n[qd]\r\nenabled=f\r\n[menu]\r\nkey_x=" + std::string(90, 'v') + "\r\n");
      { auto ss = ini_stream(2, ""); CHECK(ss.size() == 3 && !(ss[0][44] & 4) && (ss[1][44] & 4), "INI enabled: off = true (default), f = false"); }
      { auto mv = ini_stream(3, "menu"); CHECK(mv.size() == 1 && mv[0][111] == 1 && str(mv[0], 32, 80).size() == 78, "INI long value: cut to 78 and flagged"); }
      cmd(uc::cmdX_INI); wr(9); wstr(""); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errBAD_PARAM, "INI bad mode"); }
    }

    // --- 12h. FORM 0xB2: the Settings pages as rows (setup_form.hpp)
    {
      auto form = [&](uint8_t op, uint8_t n, const char* page, const char* sec = "", const char* key = "", const char* val = "") {
        cmd(uc::cmdX_FORM); wr(op); wr(n); wstr(page); wstr(sec); wstr(key); wstr(val);
      };
      auto rows = [&](const char* page, int size = 33) {
        std::vector<std::vector<uint8_t>> recs;
        form(size == 33 ? 1 : 0, 0, page);
        for (int guard = 0; guard < 200; guard++) {
          cmd(uc::cmdSTSR); if (!(st() & 0x04)) break;
          std::vector<uint8_t> r(size); for (int i = 0; i < size; i++) r[i] = rd(); recs.push_back(r);
        }
        if (size != 33) form(form::OP_DISCARD, 1, "");   // the page list opened a draft (draft.cpp): these tests look at the file
        return recs;
      };
      auto out = [&](int n) { std::vector<uint8_t> r(n); uint8_t s[4]; st4(s); if (s[0] & 0x80) { r.clear(); return r; } for (int i = 0; i < n; i++) r[i] = rd(); return r; };
      auto str = [](const std::vector<uint8_t>& r, int off) { return std::string((const char*)r.data() + off); };
      auto slurp = [&]() { std::ifstream f(root + "/mzpico.ini", std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
      auto pg = rows("", 10);
      { std::string l; for (auto& r : pg) l += str(r, 1) + "/" + std::to_string(r[0]) + " "; CHECK(l == "Card/0 Drives/6 RAMdisk/6 Clock/5 Menu/6 Config/6 Devices/6 Update/6 Exit/7 ", "FORM pages (frugal, no W): '%s'", l.c_str()); }
      writefile(root + "/mzpico.ini", "; c\r\n[sramdisk]\r\nimage=@menu\r\n[fdc]\r\nimage_disk1 = sd:/a.dsk ; note\r\nFS_DISK1=cpm\r\nmy_key=7\r\n[qd]\r\nenabled=false\r\n[pico_mgr]\r\n[foo2]\r\nx=1\r\n");
      auto il = rows("ini");
      CHECK(il.size() == 7 && il[0][0] == form::VERSION && (il[0][1] & form::PF_LIST) && il[0][2] == 6 && str(il[0], 4) == "Sections of mzpico.ini:", "FORM ini: header, 5 sections + add (%zu)", il.size());
      CHECK(il.size() == 7 && str(il[1], 4) == "sramdisk  SRAM card (boot)" && (il[1][1] & form::F_PROT) && str(il[3], 4) == "qd        (switched off)" && str(il[5], 4) == "foo2      (unknown type)" && il[6][0] == form::W_ADD, "FORM ini rows");
      form(2, 1, "ini"); { auto f = out(194); CHECK(f.size() && f[0] == form::W_LINK && str(f, 40) == "fdc" && str(f, 8) == "fdc" && str(f, 165) == "CR: its settings", "FORM field: a section row"); }
      auto fk = rows("=fdc");
      CHECK(fk.size() == 1 + 17 + 1 + 1 && str(fk[0], 4) == "[fdc]", "FORM =fdc: 17 catalog keys, a raw one, add (%zu)", fk.size());
      CHECK(fk.size() == 20 && str(fk[1], 4) == "image_disk1        sd:/a.dsk" && (fk[1][1] & form::F_SET) && fk[1][0] == form::W_FILE
            && str(fk[2], 4) == "image_disk2        -" && (fk[2][1] & form::F_DIM)
            && str(fk[5], 4) == "fs_disk1           cpm" && fk[5][0] == form::W_CHOICE
            && str(fk[9], 4) == "write_protected    false" && fk[9][0] == form::W_TOGGLE
            && str(fk[18], 4) == "my_key             7" && (fk[18][1] & form::F_RAW) && fk[19][0] == form::W_ADD, "FORM =fdc rows");
      form(2, 4, "=fdc"); { auto f = out(194); CHECK(f.size() && str(f, 40) == "fs_disk1" && str(f, 8) == "fdc" && str(f, 72) == "cpm" && str(f, 136) == "= cpm" && str(f, 165) == "Drive 1 directory format", "FORM field: a key row"); }
      form(2, 40, "=fdc"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM field past the end"); }
      // a choice steps: cpm -> auto (the key goes) -> basic
      form(3, form::ACT_NEXT, "=fdc", "fdc", "fs_disk1"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 4 && str(r, 2) == "Set: save+restart on Exit" && slurp().find("FS_DISK1") == std::string::npos, "FORM set: choice to auto deletes the key"); }
      form(3, form::ACT_NEXT, "=fdc", "fdc", "fs_disk1"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("fs_disk1=basic\r\n") != std::string::npos, "FORM set: next choice"); }
      // a toggle: false (default) -> true, and back deletes the key
      form(3, form::ACT_NEXT, "=fdc", "fdc", "write_protected"); CHECK(out(63).size() && slurp().find("write_protected=true\r\n") != std::string::npos, "FORM set: toggle on");
      form(3, form::ACT_NEXT, "=fdc", "fdc", "write_protected"); CHECK(out(63).size() && slurp().find("write_protected") == std::string::npos, "FORM set: toggle back to the default");
      form(3, form::ACT_NEXT, "=pico_mgr", "pico_mgr", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Needed for the menu" && slurp().find("enabled=false\r\n[pico_mgr]") != std::string::npos && slurp().find("[pico_mgr]\r\nenabled") == std::string::npos, "FORM set: the menu's device stays on"); }
      // numbers are range-checked here
      form(3, form::ACT_SET, "=fdc", "fdc", "base_port", "0x1FF"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Range 0x00-0xFF", "FORM set: port range ('%s')", r.size() ? str(r, 2).c_str() : ""); }
      form(3, form::ACT_SET, "=sramdisk", "sramdisk", "size", "70000"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Range 0-65535", "FORM set: int range"); }
      form(3, form::ACT_SET, "=fdc", "fdc", "base_port", "0xD8"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 14 && slurp().find("base_port=0xD8\r\n") != std::string::npos, "FORM set: a port (row %d)", r.size() ? r[1] : -1); }
      form(3, form::ACT_DEFAULT, "=fdc", "fdc", "base_port"); CHECK(out(63).size() && slurp().find("base_port") == std::string::npos, "FORM set: back to the default");
      // new keys: one that exists is refused with its row, a new one is written and found
      form(3, form::ACT_PROBE, "=fdc", "fdc", "MY_KEY"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && r[1] == 17 && str(r, 2) == "Already here: edit it", "FORM probe: an existing key"); }
      form(3, form::ACT_PROBE, "=fdc", "fdc", "other"); { auto r = out(63); CHECK(r.size() && r[0] == 0, "FORM probe: a new key"); }
      form(3, form::ACT_SET, "=fdc", "fdc", "other", "a;b"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 18 && slurp().find("other=\"a;b\"\r\n") != std::string::npos, "FORM set: a raw key, quoted (row %d)", r.size() ? r[1] : -1); }
      form(3, form::ACT_DEFAULT, "=fdc", "fdc", "other"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 0xFF, "FORM set: a deleted raw key has no row"); }
      // a value too long for the editor is locked
      writefile(root + "/mzpico.ini", "[fdc]\r\nimage_disk1=" + std::string(70, 'v') + "\r\n[cloud]\r\n");
      form(2, 0, "=fdc"); { auto f = out(194); CHECK(f.size() && (f[1] & form::F_LOCK) && str(f, 72) == "Too long: edit it on a PC", "FORM field: a long value is locked"); }
      form(3, form::ACT_SET, "=fdc", "fdc", "image_disk1", "x"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && slurp().find(std::string(70, 'v')) != std::string::npos, "FORM set refuses a locked row"); }
      // section types: a second device gets a number and opens on base_port
      auto ty = rows("types");
      { std::string l; for (size_t i = 1; i < ty.size(); i++) l += str(ty[i], 4).substr(0, str(ty[i], 4).find(' ')) + " "; CHECK(l == "sramdisk fdc qd pico_rd pico_mgr clock menu " && str(ty[0], 4).empty(), "FORM types: '%s'", l.c_str()); }
      form(3, form::ACT_SET, "types", "", "fdc"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && str(r, 31) == "fdc2" && r[1] == 14 && str(r, 2) == "Give it its own base_port" && slurp().find("[fdc2]\r\nenabled=true\r\n") != std::string::npos, "FORM add: a second fdc (row %d)", r.size() ? r[1] : -1); }
      form(3, form::ACT_SET, "types", "", "qd"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && str(r, 31) == "qd" && r[1] == 0 && str(r, 2).empty() && slurp().find("[qd]\r\nenabled=true\r\n") != std::string::npos, "FORM add: the first qd"); }
      form(3, form::ACT_SET, "types", "", "clock"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && str(r, 31) == "clock" && slurp().find("[clock]") == std::string::npos, "FORM add: a section without enabled is not written"); }
      writefile(root + "/mzpico.ini", "[menu]\r\nkey_b=x\r\n");
      form(3, form::ACT_SET, "types", "", "menu"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "It is already there", "FORM add: [menu] exists once"); }
      form(3, form::ACT_SET, "types", "", "psg"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM add: a type of another board"); }
      // Devices (issue #31): one row per device, a page per device, port checks
      // (the rules per board class: forms.cpp; here the writes, on a Frugal build)
      writefile(root + "/mzpico.ini", "[sramdisk]\r\n[pico_mgr]\r\n[fdc]\r\n[qd]\r\nenabled=false\r\n[psg]\r\n");
      auto dv = rows("Devices");
      CHECK(dv.size() == 1 + 8 + 1 && (dv[0][1] & form::PF_LIST) && str(dv[0], 4) == "Device             On  Port", "FORM Devices: 5 sections + 3 absent types + All settings (%zu)", dv.size());
      CHECK(dv.size() == 10 && str(dv[1], 4) == "SRAM card (boot)   on  0xF8" && str(dv[2], 4) == "Menu and explorer  on  0x50" && str(dv[3], 4) == "Floppy drives      on  0xD8"
            && str(dv[4], 4) == "Quick Disk         off 0xF4" && (dv[4][1] & form::F_DIM) && str(dv[5], 4) == "SN76489 sound      (Deluxe)" && (dv[5][1] & form::F_LOCK)
            && str(dv[6], 4) == "Paged RAM disk     (Deluxe)" && str(dv[7], 4) == "MZPico RAM disk    off 0x45" && str(dv[8], 4) == "8253 beeper        (Deluxe)", "FORM Devices rows");
      form(2, 8, "Devices"); { auto f = out(194); CHECK(f.size() && f[0] == form::W_LINK && str(f, 40) == "ini" && str(dv[9], 4) == "All settings (expert)...", "FORM Devices: the last row"); }
      form(2, 2, "Devices"); { auto f = out(194); CHECK(f.size() && f[0] == form::W_LINK && str(f, 40) == "dev=fdc" && str(f, 8) == "fdc" && str(f, 136) == "fdc: ports D8-DF", "FORM field: a device row"); }
      form(2, 4, "Devices"); { auto f = out(194); CHECK(f.size() && (f[1] & form::F_LOCK) && str(f, 72) == "Needs the Deluxe board", "FORM field: a device of another board"); }
      auto d1 = rows("dev=fdc");
      CHECK(d1.size() == 4 && str(d1[0], 4) == "[fdc] Floppy drives" && str(d1[1], 4) == "Switched on        yes" && d1[1][0] == form::W_TOGGLE && str(d1[2], 4) == "Base port          0xD8" && d1[2][0] == form::W_PORT
            && str(d1[3], 4) == "All its settings..." && d1[3][0] == form::W_LINK, "FORM dev=fdc rows (%zu)", d1.size());
      form(2, 2, "dev=fdc"); { auto f = out(194); CHECK(f.size() && str(f, 40) == "=fdc", "FORM field: the link to the section's keys"); }
      form(1, 0, "dev=psg"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM dev= of another board's type"); }
      form(3, form::ACT_NEXT, "dev=fdc", "fdc", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 0 && str(r, 2) == "Set: save+restart on Exit" && slurp().find("[fdc]\r\nenabled=false\r\n") != std::string::npos, "FORM dev: switched off"); }
      { auto l = rows("Devices"); CHECK(l.size() == 10 && str(l[3], 4) == "Floppy drives      off 0xD8", "FORM Devices follows the file"); }
      form(3, form::ACT_NEXT, "dev=fdc", "fdc", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("[fdc]\r\n[qd]") != std::string::npos, "FORM dev: switched on, the key goes"); }
      form(3, form::ACT_NEXT, "dev=pico_mgr", "pico_mgr", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Needed for the menu" && slurp().find("[pico_mgr]\r\n[fdc]") != std::string::npos, "FORM dev: pico_mgr stays on"); }
      { const std::string before = slurp();
        form(3, form::ACT_SET, "dev=fdc", "fdc", "base_port", "0x4E"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Port 50 is used by pico_mgr" && slurp() == before, "FORM dev: a taken port is refused ('%s')", r.size() ? str(r, 2).c_str() : ""); }
        form(3, form::ACT_SET, "dev=qd", "qd", "base_port", "0xD8"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Set, but fdc uses D8" && slurp().find("base_port=0xD8\r\n") != std::string::npos, "FORM dev: a device that is off moves with a warning"); }
        form(3, form::ACT_NEXT, "dev=qd", "qd", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Port D8 is used by fdc" && slurp().find("[qd]\r\nenabled=false\r\n") != std::string::npos, "FORM dev: and cannot be switched on there"); }
        form(3, form::ACT_DEFAULT, "dev=qd", "qd", "base_port"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 1 && slurp() == before, "FORM dev: DEL puts the port back (row %d)", r.size() ? r[1] : -1); } }
      form(3, form::ACT_SET, "dev=fdc", "fdc", "base_port", "0xb8"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 1 && slurp().find("[fdc]\r\nbase_port=0xB8\r\n") != std::string::npos, "FORM dev: a free port is written (row %d)", r.size() ? r[1] : -1); }
      { auto l = rows("Devices"); CHECK(l.size() == 10 && str(l[3], 4) == "Floppy drives      on  0xB8", "FORM Devices shows the new port"); }
      form(3, form::ACT_NEXT, "dev=pico_rd", "pico_rd", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("[pico_rd]\r\nenabled=true\r\nimage=flash:/pico_rd.img\r\nsize=64K\r\n") != std::string::npos, "FORM dev: an absent RAM disk is added as the RAM disks page adds it:\n%s", slurp().c_str()); }
      { auto l = rows("Devices"); CHECK(l.size() == 10 && str(l[6], 4) == "MZPico RAM disk    on  0x45" && str(l[7], 4) == "Paged RAM disk     (Deluxe)", "FORM Devices: the added device is a section now"); }
      // the every-key editor writes the same change and says what is wrong with it
      form(3, form::ACT_SET, "=pico_rd", "pico_rd", "base_port", "0x4F"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Set, but pico_mgr uses 50" && slurp().find("base_port=0x4F\r\n") != std::string::npos, "FORM =section: a clash is a warning ('%s')", r.size() ? str(r, 2).c_str() : ""); }
      form(1, 0, "net"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM net: Pico W only"); }
      writefile(root + "/mzpico.ini", "[menu]\r\nkey_b=x\r\n");
      // sound (this harness is a Frugal build: no sound device runs), card
      auto sn = rows("sound");
      CHECK(sn.size() == 3 && !(sn[0][1] & form::PF_LIST) && str(sn[1], 4) == "No sound device in the ini" && sn[1][2] == 3 && sn[2][2] == 4, "FORM sound without devices");
      auto cd = rows("card");
      CHECK(cd.size() == 1 + 10 && str(cd[1], 4).substr(0, 9) == "Firmware " && cd[1][3] == 9 && cd[1][2] == 3 && str(cd[2], 4) == "Board    Frugal" && str(cd[5], 4) == "Uptime   0m 0s"
            && str(cd[7], 4) == "Config   sd:/mzpico.ini" && str(cd[8], 4) == "flash:/  0 KB" && cd[8][2] == 11 && str(cd[10], 4) == "sd:/     no card" && cd[10][2] == 14, "FORM card rows (%zu)", cd.size());
      form(1, 0, "nosuch"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM unknown page"); }
      form(9, 0, "ini"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM unknown op"); }
      // INI modes still read the file after the form calls
      cmd(uc::cmdX_INI); wr(3); wstr("menu"); { uint8_t s4[4]; st4(s4); CHECK(!(s4[0] & 0x80) && (s4[0] & 0x04), "INI mode 3 after FORM"); }
      cmd(uc::cmdCLOSE);
    }

    // --- 12i. FORM op 4: the file picker's windows (setup_picker.hpp)
    {
      system(("mkdir -p " + root + "/pick/Zdir " + root + "/pick/adir " + root + "/pick/Mdir " + root + "/pick/few").c_str());
      for (int i = 0; i < 40; i++) { char n[32]; snprintf(n, sizeof(n), "/pick/%s%02d.dsk", (i & 1) ? "D" : "d", i); writefile(root + n, std::string(i * 700, 'x')); }
      writefile(root + "/pick/note.txt", "t"); writefile(root + "/pick/qd.MZQ", "q"); writefile(root + "/pick/prog.mzf", "m"); writefile(root + "/pick/old.m12", "m");
      writefile(root + "/pick/big.dsk", std::string(350000, 'b'));
      writefile(root + "/pick/" + std::string(52, 'l') + ".dsk", "l");      // sd:/pick/ + 56 = 65 > 63
      writefile(root + "/pick/" + std::string(50, 'k') + ".dsk", "k");      // 9 + 54 = 63: fits
      writefile(root + "/pick/few/one.dsk", "1");
      struct Win { std::vector<uint8_t> h; std::vector<std::string> names; std::vector<uint8_t> kinds; std::vector<std::string> sizes; bool err = false; };
      auto dir = [&](uint8_t mode, uint8_t kind, const char* path, uint8_t accept, const char* anchor = "") {
        Win w; char acc[2] = { (char)('0' + accept), 0 };
        cmd(uc::cmdX_FORM); wr(4); wr((uint8_t)(mode | (kind << 4))); wstr(path); wstr(acc); wstr(anchor); wstr("");
        { uint8_t s4[4]; st4(s4); if (s4[0] & 0x80) { w.err = true; return w; } }
        for (int guard = 0; guard < 40; guard++) {
          cmd(uc::cmdSTSR); if (!(st() & 0x04)) break;
          std::vector<uint8_t> r(67); for (int i = 0; i < 67; i++) r[i] = rd();
          if (w.h.empty()) { w.h = r; continue; }
          w.kinds.push_back(r[0]); w.sizes.push_back((const char*)r.data() + 1); w.names.push_back((const char*)r.data() + 7);
        }
        return w;
      };
      auto join = [](const Win& w) { std::string l; for (auto& n : w.names) l += n + " "; return l; };
      using namespace pick;
      // the volumes; the special values of a class are files there
      auto v = dir(M_FIRST, 0, "", A_DSK_DIR);
      CHECK(!v.err && v.h.size() && v.h[0] == VERSION && v.h[2] == 2 && join(v) == "flash: sd: " && v.kinds[0] == K_DIR && (v.h[1] & H_DIRS) && !(v.h[1] & (H_PREV | H_NEXT))
            && std::string((char*)v.h.data() + 4) == "A DSK image or a folder", "DIR volumes: '%s'", join(v).c_str());
      v = dir(M_FIRST, 0, "", A_MZF);
      CHECK(join(v) == "flash: sd: @explorer @menu " && v.kinds[3] == K_FILE && !(v.h[1] & H_DIRS), "DIR volumes + specials: '%s'", join(v).c_str());
      v = dir(M_AT, K_AUTO, "", A_MZF, "sd:");
      CHECK(join(v) == "flash: sd: @explorer @menu " && v.h[3] == 1 && !(v.h[1] & H_PREV) && v.sizes[3].empty(), "DIR volumes at sd: '%s' sel %d", join(v).c_str(), v.h[3]);
      v = dir(M_AT, K_AUTO, "", A_MZF, "@menu");
      CHECK(join(v) == "flash: sd: @explorer @menu " && v.h[3] == 3, "DIR volumes at @menu: '%s' sel %d", join(v).c_str(), v.h[3]);
      // a volume's root has ".." (to the volumes); directories first, names without case
      v = dir(M_FIRST, 0, "sd:/", A_MZF);
      CHECK(v.names.size() >= 3 && v.names[0] == ".." && v.kinds[0] == K_UP && v.kinds[1] == K_DIR, "DIR root: '%s'", join(v).c_str());
      // the first window: "..", the 4 directories, then DSK files only; the too-long name is counted
      auto w1 = dir(M_FIRST, 0, "sd:/pick/", A_DSK_DIR);
      CHECK(w1.h[2] == 14 && join(w1) == ".. adir few Mdir Zdir big.dsk d00.dsk D01.dsk d02.dsk D03.dsk d04.dsk D05.dsk d06.dsk D07.dsk " && (w1.h[1] & (H_PREV | H_NEXT)) == H_NEXT
            && std::string((char*)w1.h.data() + 33) == "1 not shown: path too long", "DIR first window: '%s' msg '%s'", join(w1).c_str(), (char*)w1.h.data() + 33);
      CHECK(w1.sizes[5] == " 341K" && w1.sizes[6] == "    0" && w1.sizes[7] == "  700" && w1.sizes[1].empty(), "DIR sizes: '%s' '%s' '%s'", w1.sizes[5].c_str(), w1.sizes[6].c_str(), w1.sizes[7].c_str());
      // paging forward by the last entry until the end: every DSK once, in order
      { std::vector<std::string> all = w1.names; Win w = w1; int pages = 1;
        while ((w.h[1] & H_NEXT) && pages < 10) { w = dir(M_AFTER, w.kinds.back(), "sd:/pick", A_DSK_DIR, w.names.back().c_str()); all.insert(all.end(), w.names.begin(), w.names.end()); pages++; }
        bool sorted = true; for (size_t i = 6; i + 1 < all.size(); i++) if (strcasecmp(all[i].c_str(), all[i + 1].c_str()) >= 0) sorted = false;
        CHECK(all.size() == 5 + 1 + 40 + 1 && pages == 4 && sorted && all.back() == std::string(50, 'k') + ".dsk" && (w.h[1] & H_PREV) && w.h[2] == 5, "DIR paging forward: %zu entries, %d windows", all.size(), pages);
        // and back from the last window: the 14 before its first entry, cursor on the last
        Win b = dir(M_BEFORE, w.kinds[0], "sd:/pick/", A_DSK_DIR, w.names[0].c_str());
        CHECK(b.h[2] == 14 && b.h[3] == 13 && b.names.back() == all[all.size() - 6] && b.names[0] == all[all.size() - 19] && (b.h[1] & (H_PREV | H_NEXT)) == (H_PREV | H_NEXT), "DIR paging back: '%s'", join(b).c_str());
      }
      // fewer than a window before the anchor: the first window, cursor before the anchor
      v = dir(M_BEFORE, K_FILE, "sd:/pick/", A_DSK_DIR, "d02.dsk");
      CHECK(join(v) == join(w1) && v.h[3] == 7 && (v.h[1] & (H_PREV | H_NEXT)) == H_NEXT, "DIR short before: sel %d", v.h[3]);
      v = dir(M_BEFORE, K_UP, "sd:/pick/", A_DSK_DIR, "..");
      CHECK(join(v) == join(w1) && v.h[3] == 0, "DIR before the first entry");
      // at an anchor from an ini value: the card finds out what it is
      v = dir(M_AT, K_AUTO, "sd:/pick/", A_DSK_DIR, "D21.dsk");
      CHECK(v.h[2] == 14 && v.names[0] == "D21.dsk" && v.h[3] == 0 && (v.h[1] & H_PREV), "DIR at a file: '%s'", join(v).c_str());
      v = dir(M_AT, K_AUTO, "sd:/pick/", A_DSK_DIR, "Mdir");
      CHECK(v.names.size() > 2 && v.names[0] == "Mdir" && v.names[1] == "Zdir" && v.names[2] == "big.dsk", "DIR at a directory: '%s'", join(v).c_str());
      v = dir(M_AT, K_DIR, "sd:/pick/", A_DSK_DIR, "mdir");    // FAT names have no case (the host stub's f_stat has)
      CHECK(v.names.size() > 2 && v.names[0] == "Mdir", "DIR at a directory, another case: '%s'", join(v).c_str());
      // near the end: the last window, the cursor on the anchor
      v = dir(M_AT, K_AUTO, "sd:/pick/", A_DSK_DIR, "d38.dsk");
      CHECK(v.h[2] == 14 && v.h[3] == 11 && v.names[11] == "d38.dsk" && v.names[13] == std::string(50, 'k') + ".dsk" && (v.h[1] & (H_PREV | H_NEXT)) == H_PREV, "DIR at a file near the end: sel %d '%s'", v.h[3], join(v).c_str());
      v = dir(M_AT, K_AUTO, "sd:/pick/few/", A_DSK_DIR, "one.dsk");
      CHECK(join(v) == ".. one.dsk " && v.h[3] == 1 && !(v.h[1] & (H_PREV | H_NEXT)), "DIR at a file of a small directory: sel %d", v.h[3]);
      v = dir(M_AT, K_AUTO, "sd:/pick/", A_DSK_DIR, "zzz.dsk");
      CHECK(join(v) == join(w1) && v.h[3] == 0, "DIR at a name past the end: the first window");
      v = dir(M_AT, K_AUTO, "sd:/pick/", A_DSK_DIR, "d10x.dsk");
      CHECK(v.names.size() && v.names[0] == "D11.dsk", "DIR at a missing file: the next one ('%s')", v.names.size() ? v.names[0].c_str() : "");
      // a letter jumps to the first name that begins with it, directories first
      v = dir(M_JUMP, 0, "sd:/pick/", A_DSK_DIR, "m");
      CHECK(v.names.size() && v.names[0] == "Mdir", "DIR jump m: '%s'", join(v).c_str());
      v = dir(M_JUMP, 0, "sd:/pick/", A_DSK_DIR, "B");
      CHECK(v.names.size() && v.names[0] == "big.dsk", "DIR jump B: '%s'", join(v).c_str());
      v = dir(M_JUMP, 0, "sd:/pick/", A_DSK_DIR, "d3");
      CHECK(v.names.size() == 14 && v.names[v.h[3]] == "d30.dsk" && v.h[3] == 3, "DIR jump d3 (near the end): sel %d '%s'", v.h[3], join(v).c_str());
      v = dir(M_JUMP, 0, "sd:/pick/", A_DSK_DIR, "q");
      CHECK(!v.err && v.h.size() && v.h[2] == 0 && v.names.empty(), "DIR jump without a match: count 0");
      // the classes
      v = dir(M_JUMP, 0, "sd:/pick/", A_MZQ_DIR, "q"); CHECK(join(v) == ".. adir few Mdir Zdir qd.MZQ " && v.h[3] == 5 && (v.h[1] & H_DIRS), "DIR MZQ class: '%s'", join(v).c_str());
      v = dir(M_FIRST, 0, "sd:/pick/", A_MZF); CHECK(join(v) == ".. adir few Mdir Zdir old.m12 prog.mzf " && !(v.h[1] & H_DIRS) && !v.h[33], "DIR MZF class: '%s'", join(v).c_str());
      v = dir(M_FIRST, 0, "sd:/pick/", A_RUN); CHECK(v.h[2] == 14 && (v.h[1] & H_NEXT), "DIR run class");
      v = dir(M_JUMP, 0, "sd:/pick/", A_ANY, "n"); CHECK(v.names.size() && v.names[v.h[3]] == "note.txt", "DIR any file");
      v = dir(M_FIRST, 0, "sd:/pick/few", A_DSK_DIR); CHECK(join(v) == ".. one.dsk " && !(v.h[1] & (H_PREV | H_NEXT)), "DIR a small directory: '%s'", join(v).c_str());
      v = dir(M_FIRST, 0, "flash:/", A_ANY); CHECK(!v.err && v.names.size() && v.names[0] == "..", "DIR flash:/");
      // errors
      v = dir(M_FIRST, 0, "sd:/nosuch/", A_ANY); CHECK(v.err, "DIR of a missing directory fails");
      v = dir(M_FIRST, 0, "sd:/pick/", 9); CHECK(v.err, "DIR unknown class");
      v = dir(7, 0, "sd:/pick/", 0); CHECK(v.err, "DIR unknown mode");
      v = dir(M_FIRST, 0, (std::string("sd:/") + std::string(70, 'p')).c_str(), 0); CHECK(v.err, "DIR path too long");
      // the stream ends cleanly and other commands follow
      cmd(uc::cmdREADDIR); wstr("sd:/pick/few"); { int n = 0; for (;;) { cmd(uc::cmdSTSR); if (!(st() & 0x04)) break; for (int i = 0; i < 55; i++) rd(); n++; } CHECK(n == 2, "READDIR after DIR (n=%d)", n); }
      // the Options rows say what they accept (FIELD aux[0])
      writefile(root + "/mzpico.ini", "[sramdisk]\r\n[fdc]\r\n[qd]\r\n[pico_rd]\r\n");
      auto aux = [&](const char* page, uint8_t row) { cmd(uc::cmdX_FORM); wr(2); wr(row); wstr(page); wstr(""); wstr(""); wstr(""); uint8_t s4[4]; st4(s4); if (s4[0] & 0x80) return -1; std::vector<uint8_t> f(194); for (auto& b : f) b = rd(); return f[0] == form::W_FILE ? (int)f[3] : -2; };
      CHECK(aux("=sramdisk", 0) == A_MZF && aux("=fdc", 3) == A_DSK_DIR && aux("=qd", 0) == A_MZQ_DIR && aux("=pico_rd", 0) == A_ANY && aux("=fdc", 4) == -2, "FIELD aux: accept classes (%d %d %d %d)", aux("=sramdisk", 0), aux("=fdc", 3), aux("=qd", 0), aux("=pico_rd", 0));
      cmd(uc::cmdCLOSE);
    }

    // --- 12j. FORM: the RAM disks page (setup_page_ramdisks.hpp, issue #30). The rules
    // per board class: forms_ramdisks.cpp; here the writes of several keys through
    // SET, and the page's view of the card's files (f_stat, f_getfree: 2000 KB free)
    {
      auto form = [&](uint8_t op, uint8_t n, const char* page, const char* sec = "", const char* key = "", const char* val = "") {
        cmd(uc::cmdX_FORM); wr(op); wr(n); wstr(page); wstr(sec); wstr(key); wstr(val);
      };
      auto rows = [&](const char* page) {
        std::vector<std::string> recs;
        form(1, 0, page);
        for (int guard = 0; guard < 200; guard++) {
          cmd(uc::cmdSTSR); if (!(st() & 0x04)) break;
          std::vector<uint8_t> r(33); for (int i = 0; i < 33; i++) r[i] = rd();
          recs.push_back(std::string((const char*)r.data() + 4));
        }
        return recs;
      };
      auto out = [&](int n) { std::vector<uint8_t> r(n); uint8_t s[4]; st4(s); if (s[0] & 0x80) { r.clear(); return r; } for (int i = 0; i < n; i++) r[i] = rd(); return r; };
      auto str = [](const std::vector<uint8_t>& r, int off) { return std::string((const char*)r.data() + off); };
      auto slurp = [&]() { std::ifstream f(root + "/mzpico.ini", std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
      rdpage::rd_sim_ram_free = 150 * 1024;
      writefile(fl + "/pico_rd.img", std::string(65536, '\0'));
      writefile(fl + "/POP800RD.IMG", std::string(524288, '\0'));
      writefile(root + "/mzpico.ini", "[sramdisk]\r\n[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=65536\r\n[pico_mgr]\r\n");
      auto pg = rows("RAMdisk");
      CHECK(pg.size() == 8 && pg[0] == "RAM disks (after a restart)" && pg[1] == "MZPico RAM disk    on" && pg[2] == "  Size      64K" && pg[3] == "  Storage   a file"
            && pg[4] == "  Image     flash:/pico_rd.i" && pg[5] == "  Read only no" && pg[6] == "  Fits?     yes" && pg[7] == "Paged RAM disk     (Deluxe)", "FORM RAMdisk rows (%zu)", pg.size());
      form(2, 5, "RAMdisk"); { auto f = out(194); CHECK(f.size() && f[0] == form::W_INFO && str(f, 8) == "pico_rd" && str(f, 136) == "RAM: needs 1K, has 150K" && str(f, 165) == "flash:/ the image is there", "FORM field: the fit row ('%s')", f.size() ? str(f, 136).c_str() : ""); }
      form(2, 3, "RAMdisk"); { auto f = out(194); CHECK(f.size() && f[0] == form::W_FILE && f[3] == 0 && str(f, 40) == "image" && str(f, 72) == "flash:/pico_rd.img", "FORM field: the image row, any file"); }
      // the picker's answer: an image that is there brings its size - two keys in one SET
      form(3, form::ACT_SET, "RAMdisk", "pico_rd", "image", "flash:/POP800RD.IMG");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 3 && str(r, 2) == "Set: size is the image's"
            && slurp() == "[sramdisk]\r\n[pico_rd]\r\nimage=flash:/POP800RD.IMG\r\nsize=512K\r\n[pico_mgr]\r\n", "FORM RAMdisk: image + size ('%s')", slurp().c_str()); }
      // a file -> image+RAM: mode=cow; the Advanced link appears
      form(3, form::ACT_NEXT, "RAMdisk", "pico_rd", "storage");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 2 && str(r, 2) == "Set: save+restart on Exit" && slurp().find("size=512K\r\nmode=cow\r\n[pico_mgr]") != std::string::npos, "FORM RAMdisk: to cow ('%s')", slurp().c_str()); }
      { auto l = rows("RAMdisk"); CHECK(l.size() == 9 && l[3] == "  Storage   image+RAM (cow)" && l[7] == "  Advanced...", "FORM RAMdisk: the cow rows (%zu)", l.size()); }
      form(2, 6, "RAMdisk"); { auto f = out(194); CHECK(f.size() && f[0] == form::W_LINK && str(f, 40) == "rdadv=pico_rd", "FORM field: the Advanced link"); }
      { auto a = rows("rdadv=pico_rd"); CHECK(a.size() == 7 && a[0] == "[pico_rd] image+RAM (cow)" && a[1] == "Pool, KB       72" && a[5] == "Fits in RAM?   yes", "FORM rdadv rows (%zu)", a.size()); }
      form(3, form::ACT_SET, "rdadv=pico_rd", "pico_rd", "cow_pool", "100"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 0 && slurp().find("cow_pool=100\r\n") != std::string::npos, "FORM rdadv: the pool"); }
      form(3, form::ACT_SET, "rdadv=pico_rd", "pico_rd", "cow_pool", "250"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Needs 255K of RAM, has 150K" && slurp().find("cow_pool=100\r\n") != std::string::npos, "FORM rdadv: a pool the RAM cannot hold ('%s')", r.size() ? str(r, 2).c_str() : ""); }
      form(3, form::ACT_NEXT, "rdadv=pico_rd", "pico_rd", "learn"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 1 && slurp().find("learn=true\r\n") != std::string::npos, "FORM rdadv: learn"); }
      // image+RAM -> RAM: image, mode and the size only flash could hold - three keys
      form(3, form::ACT_NEXT, "RAMdisk", "pico_rd", "storage");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 2 && str(r, 2) == "Set: 64K is what RAM holds"
            && slurp() == "[sramdisk]\r\n[pico_rd]\r\nsize=64K\r\ncow_pool=100\r\nlearn=true\r\n[pico_mgr]\r\n", "FORM RAMdisk: to RAM ('%s')", slurp().c_str()); }
      // RAM -> a file: the default image, which is there
      form(3, form::ACT_NEXT, "RAMdisk", "pico_rd", "storage"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("image=flash:/pico_rd.img\r\n") != std::string::npos, "FORM RAMdisk: to a file"); }
      // sizes: 1M is 960K more than the 64K file, the stub's volume has 2000K
      form(3, form::ACT_SET, "RAMdisk", "pico_rd", "size", "1M"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("size=1M\r\n") != std::string::npos, "FORM RAMdisk: 1M"); }
      form(2, 5, "RAMdisk"); { auto f = out(194); CHECK(f.size() && str(f, 165) == "flash:/ needs 960K, has 1.9M", "FORM field: the volume line ('%s')", f.size() ? str(f, 165).c_str() : ""); }
      form(3, form::ACT_NEXT, "RAMdisk", "pico_rd", "size"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 1 && slurp().find("size=64K\r\n") != std::string::npos, "FORM RAMdisk: the round of sizes"); }
      // off and on; a disk that is not in the file comes with the default ini's keys
      form(3, form::ACT_NEXT, "RAMdisk", "pico_rd", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 0 && slurp().find("enabled=false\r\n") != std::string::npos, "FORM RAMdisk: off"); }
      form(3, form::ACT_NEXT, "RAMdisk", "pico_rd", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("enabled") == std::string::npos, "FORM RAMdisk: on, the key goes"); }
      writefile(root + "/mzpico.ini", "[sramdisk]\r\n[pico_mgr]\r\n");
      form(3, form::ACT_NEXT, "RAMdisk", "pico_rd", "enabled");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp() == "[sramdisk]\r\n[pico_mgr]\r\n[pico_rd]\r\nenabled=true\r\nimage=flash:/pico_rd.img\r\n", "FORM RAMdisk: added ('%s')", slurp().c_str()); }
      // refusals write nothing
      { rdpage::rd_sim_ram_free = 40 * 1024;
        const std::string before = slurp();
        form(3, form::ACT_DEFAULT, "RAMdisk", "pico_rd", "storage"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Needs 64K of RAM, has 40K" && slurp() == before, "FORM RAMdisk: RAM that is not there ('%s')", r.size() ? str(r, 2).c_str() : ""); }
        form(3, form::ACT_SET, "RAMdisk", "pico_rd", "image", "cloud:/x.img"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && slurp() == before, "FORM RAMdisk: no such volume ('%s')", r.size() ? str(r, 2).c_str() : ""); }
        form(3, form::ACT_NEXT, "RAMdisk", "ramdisk", "enabled"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM && slurp() == before, "FORM RAMdisk: no paged disk on Frugal"); }
        form(3, form::ACT_NEXT, "RAMdisk", "fdc", "enabled"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM RAMdisk: another device's section"); } }
      form(1, 0, "rdadv=fdc"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM rdadv= of another device"); }
      rdpage::rd_sim_ram_free = 0;
      writefile(root + "/mzpico.ini", "[menu]\r\nkey_b=x\r\n");
      cmd(uc::cmdCLOSE);
    }

    // --- 12l. FORM pages "Menu" / "menu=<key>": the boot menu's entries (setup_page_menu.hpp, issue #29)
    {
      auto form = [&](uint8_t op, uint8_t n, const char* page, const char* sec = "", const char* key = "", const char* val = "") {
        cmd(uc::cmdX_FORM); wr(op); wr(n); wstr(page); wstr(sec); wstr(key); wstr(val);
      };
      auto rows = [&](const char* page) {
        std::vector<std::vector<uint8_t>> recs;
        form(1, 0, page);
        for (int guard = 0; guard < 200; guard++) {
          cmd(uc::cmdSTSR); if (!(st() & 0x04)) break;
          std::vector<uint8_t> r(33); for (int i = 0; i < 33; i++) r[i] = rd(); recs.push_back(r);
        }
        return recs;
      };
      auto out = [&](int n) { std::vector<uint8_t> r(n); uint8_t s[4]; st4(s); if (s[0] & 0x80) { r.clear(); return r; } for (int i = 0; i < n; i++) r[i] = rd(); return r; };
      auto str = [](const std::vector<uint8_t>& r, int off) { return r.empty() ? std::string("(error)") : std::string((const char*)r.data() + off); };
      auto slurp = [&]() { std::ifstream f(root + "/mzpico.ini", std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
      auto has = [&](const std::string& t) { return slurp().find(t) != std::string::npos; };
      // what the menu program gets: GETCONFIG menu, "key=value " per record, in order
      auto ram = [&]() { std::string l; cmd(uc::cmdX_GETCONFIG); wstr("menu"); while (st() & 0x04) { char rec[80]; for (int i = 0; i < 80; i++) rec[i] = (char)rd(); l += std::string(rec) + "=" + std::string(rec + 16) + " "; } return l; };
      auto set = [&](const char* page, uint8_t act, const char* key, const char* val = "") { form(3, act, page, "", key, val); return out(63); };
      auto field = [&](const char* page, uint8_t n) { form(2, n, page); return out(194); };
      // the default ini's [menu], as boot loads it
      const std::string head = "; c\r\n[menu]\r\nkey_b=Basic|@basic\r\nkey_e=Explorer|@explorer\r\n;key_1=My game|sd:/games/game.mzf\r\n\r\n[sramdisk]\r\n;image=sd:/program.mzf\r\n\r\n[pico_mgr]\r\n";
      auto fresh = [&](const std::string& ini) {
        writefile(root + "/mzpico.ini", ini);
        picoConfig.clear();
        picoConfig.emplace_back("menu", SectionConfig{{"key_b", "Basic|@basic"}, {"key_e", "Explorer|@explorer"}});
      };
      fresh(head);
      auto l = rows("Menu");
      CHECK(l.size() == 5 && (l[0][1] & form::PF_LIST) && str(l[0], 4) == "Key and name          Starts", "Menu: header + 2 entries + add + power-on (%zu)", l.size());
      CHECK(l.size() == 5 && str(l[1], 4) == "B Basic               @basic" && l[1][0] == form::W_LINK && (l[1][1] & form::F_SET) && !(l[1][1] & form::F_DIM)
            && str(l[2], 4) == "E Explorer         @explorer" && str(l[3], 4) == " Add an entry...    2 of 13" && l[3][0] == form::W_FILE
            && str(l[4], 4) == "At power-on  Boot menu" && l[4][0] == form::W_FILE && (l[4][1] & form::F_DIM), "Menu rows: '%s' '%s' '%s' '%s'", str(l[1], 4).c_str(), str(l[2], 4).c_str(), str(l[3], 4).c_str(), str(l[4], 4).c_str());
      { auto f = field("Menu", 0); CHECK(str(f, 40) == "menu=key_b" && str(f, 8) == "key_b" && str(f, 72) == "Remove B from the menu? Y/N" && str(f, 136) == "-> @basic" && str(f, 165) == "CR: change   DEL: remove", "Menu field: an entry ('%s' '%s')", str(f, 72).c_str(), str(f, 136).c_str()); }
      { auto f = field("Menu", 2); CHECK(f.size() && f[0] == form::W_FILE && f[3] == pick::A_RUN && str(f, 40) == "+" && str(f, 72).empty() && !(f[1] & form::F_LOCK), "Menu field: add = the picker, class run"); }
      { auto f = field("Menu", 3); CHECK(f.size() && f[3] == pick::A_MZF && str(f, 40) == "power" && str(f, 8) == "sramdisk" && str(f, 72) == "@menu" && str(f, 136) == "= @menu" && str(f, 165) == "Applies after a restart", "Menu field: power-on"); }
      // add: a free key (F of "flappy" is built in: the first free digit), named after the file; the menu's copy follows
      { auto r = set("Menu", form::ACT_SET, "+", "sd:/games/flappy.mzf");
        CHECK(r.size() && r[0] == 0 && r[1] == 2 && str(r, 2) == "Added on key 1" && str(r, 31) == "menu=key_1", "Menu add: '%s' '%s' row %d", str(r, 2).c_str(), str(r, 31).c_str(), r.size() ? r[1] : -1);
        CHECK(has("key_e=Explorer|@explorer\r\n;key_1=My game|sd:/games/game.mzf\r\nkey_1=flappy|sd:/games/flappy.mzf\r\n\r\n[sramdisk]"), "Menu add: the ini '%s'", slurp().c_str());
        CHECK(ram() == "key_b=Basic|@basic key_e=Explorer|@explorer key_1=flappy|sd:/games/flappy.mzf ", "Menu add: the menu's copy '%s'", ram().c_str()); }
      { auto r = set("Menu", form::ACT_SET, "+", "@setup"); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Added on key 2" && has("key_2=Setup|@setup\r\n"), "Menu add: @setup is not put on S ('%s')", str(r, 2).c_str()); }
      { auto r = set("Menu", form::ACT_SET, "+", "sd:/disks/Zork I.DSK"); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Added on key Z" && str(r, 31) == "menu=key_z" && has("key_z=Zork I|sd:/disks/Zork I.DSK\r\n"), "Menu add: the name's first letter ('%s')", str(r, 2).c_str()); }
      { const std::string before = slurp();
        auto r = set("Menu", form::ACT_SET, "+", "sd:/note.txt"); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Not MZF, M12, DSK or MZQ", "Menu add: not launchable");
        r = set("Menu", form::ACT_SET, "+", "@nosuch"); CHECK(r.size() && r[0] == 1, "Menu add: an unknown @ program");
        r = set("Menu", form::ACT_SET, "+", ("sd:/" + std::string(54, 'p') + ".mzf").c_str()); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Path too long for the menu", "Menu add: no room for a name");
        CHECK(slurp() == before, "Menu add: refusals write nothing"); }
      { auto r = set("Menu", form::ACT_SET, "+", ("sd:/" + std::string(40, 'q') + ".mzf").c_str()); CHECK(r.size() && r[0] == 0 && has("key_q") == false && has("key_3=" + std::string(14, 'q') + "|sd:/"), "Menu add: the name is cut to what the value holds ('%s')", str(r, 2).c_str());
        set("Menu", form::ACT_DEFAULT, "menu=key_3"); }
      l = rows("Menu");
      CHECK(l.size() == 8 && str(l[3], 4) == "1 flappy          flappy.mzf" && str(l[4], 4) == "2 Setup               @setup" && str(l[5], 4) == "Z Zork I          Zork I.DSK" && str(l[6], 4) == " Add an entry...    5 of 13", "Menu rows after adds: '%s' '%s' '%s'", str(l[3], 4).c_str(), str(l[5], 4).c_str(), str(l[6], 4).c_str());
      // one entry
      auto e = rows("menu=key_1");
      CHECK(e.size() == 6 && str(e[0], 4) == "Menu entry 1        3rd of 5" && str(e[4], 4) == "Move up" && e[4][0] == form::W_CHOICE && str(e[5], 4) == "Move down" && str(e[1], 4) == "Key     1" && e[1][0] == form::W_TEXT && str(e[2], 4) == "Name    flappy" && str(e[3], 4) == "Starts  sd:/games/flappy.mzf" && e[3][0] == form::W_FILE, "menu=key_1 rows (%zu)", e.size());
      { auto f = field("menu=key_1", 1); CHECK(str(f, 40) == "Name" && str(f, 72) == "flappy" && str(f, 136) == "6 of 24 characters", "entry field: name"); }
      { auto f = field("menu=key_1", 2); CHECK(f.size() && f[3] == pick::A_RUN && str(f, 40) == "Starts" && str(f, 72) == "sd:/games/flappy.mzf", "entry field: target"); }
      // awkward characters go through the ini's quoting and come back
      { auto r = set("menu=key_1", form::ACT_SET, "Name", "A;b #1 \"q\" 'x' \\");
        CHECK(r.size() && r[0] == 0 && r[1] == 1 && str(r, 2) == "The menu shows it once saved", "entry name: awkward characters ('%s')", str(r, 2).c_str());
        CHECK(has("key_1=\"A;b #1 \\\"q\\\" 'x' \\\\|sd:/games/flappy.mzf\"\r\n"), "entry name: quoted in the ini '%s'", slurp().c_str());
        auto f = field("menu=key_1", 1); CHECK(str(f, 72) == "A;b #1 \"q\" 'x' \\", "entry name: read back '%s'", str(f, 72).c_str());
        CHECK(ram().find("key_1=A;b #1 \"q\" 'x' \\|sd:/games/flappy.mzf ") != std::string::npos, "entry name: the menu's copy is unquoted '%s'", ram().c_str()); }
      { auto r = set("menu=key_1", form::ACT_SET, "Name", "  Flappy Bird  "); CHECK(r.size() && r[0] == 0 && has("key_1=Flappy Bird|sd:/games/flappy.mzf\r\n"), "entry name: blanks trimmed"); }
      { const std::string before = slurp();
        auto r = set("menu=key_1", form::ACT_SET, "Name", "a|b"); CHECK(r.size() && r[0] == 1 && str(r, 2) == "No vertical bar in a name", "entry name: no bar");
        r = set("menu=key_1", form::ACT_SET, "Name", ""); CHECK(r.size() && r[0] == 1 && str(r, 2) == "It needs a name", "entry name: not empty");
        r = set("menu=key_1", form::ACT_SET, "Name", std::string(25, 'n').c_str()); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Too long: 24 characters fit", "entry name: 24 at most ('%s')", str(r, 2).c_str());
        r = set("menu=key_1", form::ACT_SET, "Key", "f"); CHECK(r.size() && r[0] == 1 && str(r, 2) == "F Q C M S are built-in keys", "entry key: F is built in");
        r = set("menu=key_1", form::ACT_SET, "Key", "S"); CHECK(r.size() && r[0] == 1 && str(r, 2) == "F Q C M S are built-in keys", "entry key: S would hide Settings");
        r = set("menu=key_1", form::ACT_SET, "Key", "b"); CHECK(r.size() && r[0] == 1 && str(r, 2) == "B is taken: Basic", "entry key: a duplicate ('%s')", str(r, 2).c_str());
        r = set("menu=key_1", form::ACT_SET, "Key", "ab"); CHECK(r.size() && r[0] == 1 && str(r, 2) == "One key: A-Z or 0-9", "entry key: one character");
        r = set("menu=key_1", form::ACT_SET, "Key", "+"); CHECK(r.size() && r[0] == 1, "entry key: letters and digits");
        r = set("menu=key_1", form::ACT_SET, "Starts", "sd:/a.txt"); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Not MZF, M12, DSK or MZQ", "entry target: launchable only");
        r = set("menu=key_1", form::ACT_SET, "Starts", ""); CHECK(r.size() && r[0] == 1 && str(r, 2) == "An entry needs a target", "entry target: not empty");
        r = set("menu=key_1", form::ACT_SET, "Starts", ("sd:/" + std::string(50, 'p') + ".mzq").c_str()); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Path too long: shorten name", "entry target: name|target must fit");
        r = set("menu=key_1", form::ACT_SET, "Key", "1"); CHECK(r.size() && r[0] == 0 && str(r, 2).empty(), "entry key: unchanged");
        CHECK(slurp() == before, "entry: refusals write nothing");
        form(3, form::ACT_NEXT, "menu=key_1", "", "Name"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "entry: only SET"); }
        form(3, form::ACT_SET, "menu=key_1", "", "other", "x"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "entry: its three rows only"); } }
      { auto r = set("menu=key_1", form::ACT_SET, "Starts", "sd:/games/bird.m12"); CHECK(r.size() && r[0] == 0 && r[1] == 2 && has("key_1=Flappy Bird|sd:/games/bird.m12\r\n"), "entry target: written (row %d)", r.size() ? r[1] : -1); }
      // a new key: the entry's line is renamed where it stands (issue #44); the old page is empty (the Z80 returns to the list)
      { auto r = set("menu=key_1", form::ACT_SET, "Key", "x");
        CHECK(r.size() && r[0] == 0 && r[1] == 0xFF && str(r, 2) == "Set: it is on key X now" && has("\r\n;key_1=My game|sd:/games/game.mzf\r\nkey_x=Flappy Bird|sd:/games/bird.m12\r\nkey_2=Setup|@setup\r\n") && !has("\r\nkey_1="), "entry key: changed ('%s') '%s'", str(r, 2).c_str(), slurp().c_str());
        CHECK(ram() == "key_b=Basic|@basic key_e=Explorer|@explorer key_x=Flappy Bird|sd:/games/bird.m12 key_2=Setup|@setup key_z=Zork I|sd:/disks/Zork I.DSK ", "entry key: the menu's copy keeps the entry's place '%s'", ram().c_str());
        auto gone = rows("menu=key_1"); CHECK(gone.size() == 1 && gone[0][2] == 0, "entry key: the old page is empty (%zu)", gone.size());
        auto now = rows("menu=key_x"); CHECK(now.size() == 6 && str(now[0], 4) == "Menu entry X        3rd of 5", "entry key: the new page, at the old place '%s'", now.size() ? str(now[0], 4).c_str() : ""); }
      // remove (the Z80 asks first: the row's edit text)
      { auto r = set("Menu", form::ACT_DEFAULT, "menu=key_2"); CHECK(r.size() && r[0] == 0 && r[1] == 3 && str(r, 2) == "Removed from the menu" && !has("key_2=") && ram().find("key_2") == std::string::npos, "Menu remove (row %d) '%s'", r.size() ? r[1] : -1, ram().c_str());
        r = set("Menu", form::ACT_DEFAULT, "menu=key_2"); CHECK(r.size() && r[0] == 1 && str(r, 2) == "It is gone already", "Menu remove: twice");
        form(3, form::ACT_SET, "Menu", "", "menu=key_b", "x"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "Menu: an entry row takes DEL only"); } }
      // 13 entries fit the menu (18 items: F Q C M, 13, Settings)
      { for (int i = 0; i < 9; i++) { auto r = set("Menu", form::ACT_SET, "+", "@basic"); CHECK(r.size() && r[0] == 0, "Menu add %d of the fill", i); }
        l = rows("Menu");
        CHECK(l.size() == 16 && str(l[14], 4) == " Add an entry...    13 of 13" && (l[14][1] & form::F_LOCK), "Menu full: 13 entries, add locked (%zu) '%s'", l.size(), l.size() > 14 ? str(l[14], 4).c_str() : "");
        { auto f = field("Menu", 13); CHECK(str(f, 72) == "The menu is full: 13 entries", "Menu full: the lock text"); }
        const std::string before = slurp();
        auto r = set("Menu", form::ACT_SET, "+", "@basic"); CHECK(r.size() && r[0] == 1 && str(r, 2) == "The menu is full: 13 entries" && slurp() == before, "Menu full: add refused");
        { std::string keys; for (size_t i = 1; i < 14 && i < l.size(); i++) keys += (char)l[i][4]; CHECK(keys == "BEXZ123456789", "Menu fill: the keys in order '%s'", keys.c_str()); } }
      // hand-edited files: S, a built-in key, a 14th entry, no target, a twin, a long value
      fresh("[Menu]\r\nKEY_S=Mine|@basic\r\nkey_q=Quick|sd:/q.mzq\r\nkey_n=Nothing\r\nkey_d=One|@basic\r\nkey_dd=Two|@basic\r\nkey_l=" + std::string(70, 'v') + "|@basic\r\nother=1\r\n");
      l = rows("Menu");
      CHECK(l.size() == 9 && str(l[1], 4) == "S Mine                @basic" && str(l[3], 4) == "N Nothing" && (l[3][1] & form::F_DIM) && (l[6][1] & form::F_LOCK), "Menu: a hand-edited section (%zu)", l.size());
      CHECK(l.size() == 9 && str(l[7], 4) == " Add an entry...    4 of 13", "Menu: only what the menu program takes is counted '%s'", l.size() == 9 ? str(l[7], 4).c_str() : "");
      fresh("[menu]\r\nkey_a=A name of thirty characters ..|@basic\r\n");
      { auto f = field("Menu", 0); CHECK(str(f, 165) == "Name over 24: it is cut", "Menu: a name the menu cuts ('%s')", str(f, 165).c_str());
        auto r = set("menu=key_a", form::ACT_SET, "Starts", "@explorer"); CHECK(r.size() && r[0] == 0, "entry: a long name does not block other rows"); }
      fresh("[Menu]\r\nKEY_S=Mine|@basic\r\nkey_q=Quick|sd:/q.mzq\r\nkey_n=Nothing\r\nkey_d=One|@basic\r\nkey_dd=Two|@basic\r\nkey_l=" + std::string(70, 'v') + "|@basic\r\nother=1\r\n");
      { auto f = field("Menu", 0); CHECK(str(f, 165) == "Takes S: Setup is hidden" && str(f, 40) == "menu=key_s", "Menu: key_s says what it does ('%s')", str(f, 165).c_str());
        f = field("Menu", 1); CHECK(str(f, 165) == "Q is built in: use another", "Menu: a built-in key ('%s')", str(f, 165).c_str());
        f = field("Menu", 2); CHECK(str(f, 136) == "Starts nothing: no target", "Menu: an entry without a target");
        f = field("Menu", 4); CHECK(str(f, 165) == "Its key is taken: change it" && str(f, 40) == "menu=key_dd", "Menu: a second entry on a key ('%s')", str(f, 165).c_str());
        f = field("Menu", 5); CHECK(str(f, 72) == "Too long: edit it on a PC", "Menu: a long value is locked"); }
      { auto r = set("menu=key_l", form::ACT_SET, "Name", "x"); CHECK(r.size() && r[0] == 1 && has(std::string(70, 'v')), "entry: a locked one is not written");
        r = set("menu=key_s", form::ACT_SET, "Name", "Still mine"); CHECK(r.size() && r[0] == 0 && has("KEY_S") == false && has("key_s=Still mine|@basic\r\n"), "entry: an existing key_s can be edited '%s'", slurp().c_str());
        r = set("menu=key_n", form::ACT_SET, "Starts", "@explorer"); CHECK(r.size() && r[0] == 0 && has("key_n=Nothing|@explorer\r\n"), "entry: a target for one that had none");
        r = set("menu=key_dd", form::ACT_SET, "Key", "d"); CHECK(r.size() && r[0] == 1 && str(r, 2) == "D is taken: One", "entry: the twin cannot take the key");
        r = set("menu=key_dd", form::ACT_SET, "Key", "7"); CHECK(r.size() && r[0] == 0 && has("key_7=Two|@basic\r\n") && !has("key_dd"), "entry: the twin moves to a key of its own");
        r = set("menu=key_s", form::ACT_SET, "Key", "t"); CHECK(r.size() && r[0] == 0 && has("key_t=Still mine|@basic\r\n") && !has("key_s"), "entry: S is given back"); }
      { std::string ini = "[menu]\r\n"; for (int i = 0; i < 15; i++) ini += std::string("key_") + (char)('a' + i) + "=N|@basic\r\n";
        fresh(ini); l = rows("Menu");
        CHECK(l.size() == 18 && !(l[13][1] & form::F_DIM) && (l[14][1] & form::F_DIM) && (l[16][1] & form::F_LOCK), "Menu: entries past the 13th are dim");
        auto f = field("Menu", 13); CHECK(str(f, 165) == "Not shown: the menu holds 13", "Menu: why ('%s')", str(f, 165).c_str());
        f = field("Menu", 16); CHECK(f.size() && (f[1] & form::F_LOCK) && str(f, 72) == "No SRAM card: see Devices", "Menu: power-on without an sramdisk section"); 
        auto r = set("Menu", form::ACT_SET, "power", "sd:/a.mzf"); CHECK(r.size() && r[0] == 1 && !has("sramdisk"), "Menu: and it is not created here"); }
      // a file without [menu]: the first entry creates it
      fresh("[sramdisk]\r\nimage = @menu\r\n[pico_mgr]\r\n"); picoConfig.clear();
      l = rows("Menu"); CHECK(l.size() == 3 && str(l[1], 4) == " Add an entry...    0 of 13" && (l[2][1] & form::F_SET), "Menu: no entries (%zu)", l.size());
      { auto r = set("Menu", form::ACT_SET, "+", "@explorer"); CHECK(r.size() && r[0] == 0 && r[1] == 0 && str(r, 2) == "Added on key E" && has("[menu]\r\nkey_e=Explorer|@explorer\r\n") && ram() == "key_e=Explorer|@explorer ", "Menu: the first entry '%s'", slurp().c_str()); }
      // what starts at power-on: [sramdisk] image
      { auto r = set("Menu", form::ACT_SET, "power", "sd:/games/a.mzf");
        CHECK(r.size() && r[0] == 0 && r[1] == 2 && str(r, 2) == "No boot menu after restart!" && has("[sramdisk]\r\nimage=sd:/games/a.mzf\r\n"), "power-on: a program ('%s' row %d)", str(r, 2).c_str(), r.size() ? r[1] : -1);
        l = rows("Menu"); CHECK(l.size() == 4 && str(l[3], 4) == "At power-on  a.mzf" && (l[3][1] & form::F_SET), "power-on: the row '%s'", str(l[3], 4).c_str());
        auto f = field("Menu", 2); CHECK(str(f, 72) == "sd:/games/a.mzf" && str(f, 136) == "= sd:/games/a.mzf" && str(f, 165) == "No boot menu then! DEL: menu", "power-on: the field");
        r = set("Menu", form::ACT_SET, "power", "sd:/a.dsk"); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Pick an MZF or M12 program" && has("image=sd:/games/a.mzf"), "power-on: programs only");
        r = set("Menu", form::ACT_SET, "power", "@basic"); CHECK(r.size() && r[0] == 1, "power-on: @menu and @explorer only");
        r = set("Menu", form::ACT_SET, "power", "@explorer"); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Set: save+restart on Exit" && has("image=@explorer\r\n"), "power-on: the explorer");
        l = rows("Menu"); CHECK(l.size() == 4 && str(l[3], 4) == "At power-on  File explorer", "power-on: its label");
        r = set("Menu", form::ACT_SET, "power", "@menu"); CHECK(r.size() && r[0] == 0 && has("[sramdisk]\r\n[pico_mgr]"), "power-on: @menu is the default, the key goes '%s'", slurp().c_str());
        set("Menu", form::ACT_SET, "power", "sd:/b.M12");
        r = set("Menu", form::ACT_DEFAULT, "power"); CHECK(r.size() && r[0] == 0 && has("[sramdisk]\r\n[pico_mgr]"), "power-on: DEL = the boot menu");
        l = rows("Menu"); CHECK(l.size() == 4 && str(l[3], 4) == "At power-on  Boot menu" && (l[3][1] & form::F_DIM), "power-on: back"); }
      // --- 12k. the order of the entries (issue #44): ini_move.hpp, Move up / Move down, a key change in place
      {
        // the primitive on text: everything but the two lines stays byte for byte
        auto T = [](const std::string& in, const char* sec, ini_move::Op op, const char* a, const char* b, const char* val = nullptr) {
          char* o = nullptr; size_t n = 0;
          const FRESULT r = ini_move::text(in.data(), in.size(), sec, op, a, b, val, &o, &n);
          std::string s = r == FR_OK ? std::string(o, n) : "ERR " + std::to_string((int)r);
          free(o);
          return s;
        };
        const ini_move::Op SW = ini_move::SWAP, RN = ini_move::RENAME;
        { // comments between the entries, trailing comments, a quoted value, indentation, CRLF, the same key in another section
          const std::string a = "; top\r\n[other]\r\nkey_b=not this\r\n\r\n[ Menu ]\r\n; about b\r\nkey_b = Basic|@basic ; the basic\r\n\r\n# about e\r\n  key_e=\"Ex;plorer|@explorer\"\r\nother=1\r\n; the SRAM card\r\n[sramdisk]\r\nkey_e=nor this\r\n";
          const std::string b = "; top\r\n[other]\r\nkey_b=not this\r\n\r\n[ Menu ]\r\n; about b\r\n  key_e=\"Ex;plorer|@explorer\"\r\n\r\n# about e\r\nkey_b = Basic|@basic ; the basic\r\nother=1\r\n; the SRAM card\r\n[sramdisk]\r\nkey_e=nor this\r\n";
          CHECK(T(a, "menu", SW, "key_b", "key_e") == b, "ini_move swap: the lines trade places, the rest stays '%s'", T(a, "menu", SW, "key_b", "key_e").c_str());
          CHECK(T(a, "menu", SW, "key_e", "key_b") == b, "ini_move swap: either way round");
          CHECK(T(b, "MENU", SW, "KEY_B", "Key_E") == a, "ini_move swap: twice is the file as it was; names without case");
          CHECK(T(a, "menu", SW, "key_b", "other").find("[ Menu ]\r\n; about b\r\nother=1\r\n\r\n# about e\r\n  key_e=\"Ex;plorer|@explorer\"\r\nkey_b = Basic|@basic ; the basic\r\n; the SRAM card") != std::string::npos, "ini_move swap: any two keys of the section");
          CHECK(T(a, "menu", SW, "key_b", "key_x") == "ERR 4" && T(a, "nosuch", SW, "key_b", "key_e") == "ERR 4" && T(a, "menu", SW, "key_b", "key_B") == "ERR 19" && T(a, "menu", ini_move::NONE, "key_b", "key_e") == "ERR 19", "ini_move swap: a missing key, a missing section, one key twice");
          // rename: the key's name only; with a value: the value too, the comment goes (as rewrite_ini)
          CHECK(T(a, "menu", RN, "key_b", "key_x").find("; about b\r\nkey_x = Basic|@basic ; the basic\r\n\r\n# about e") != std::string::npos && T(a, "menu", RN, "key_b", "key_x").size() == a.size(), "ini_move rename: in place, value and comment kept");
          CHECK(T(a, "menu", RN, "key_e", "key_explorer").find("# about e\r\n  key_explorer=\"Ex;plorer|@explorer\"\r\nother=1") != std::string::npos, "ini_move rename: indentation and quoting kept");
          CHECK(T(a, "menu", RN, "key_b", "key_x", "New|@basic").find("; about b\r\nkey_x = New|@basic\r\n\r\n# about e") != std::string::npos, "ini_move rename with a value '%s'", T(a, "menu", RN, "key_b", "key_x", "New|@basic").c_str());
          CHECK(T(a, "menu", RN, "key_b", "KEY_B").find("; about b\r\nKEY_B = Basic|@basic ; the basic\r\n") != std::string::npos, "ini_move rename: the same key in another case");
          CHECK(T(a, "menu", RN, "key_b", "key_e") == "ERR 8" && T(a, "menu", RN, "key_x", "key_y") == "ERR 4" && T(a, "menu", RN, "key_b", "a=b") == "ERR 19" && T(a, "menu", RN, "key_b", "k y") == "ERR 19" && T(a, "menu", RN, "key_b", "key_x", "a\nb") == "ERR 19", "ini_move rename: a key that exists, a missing one, bad names");
          { std::string x = T(a, "menu", RN, "key_b", "key_x"); CHECK(x.substr(0, x.find("key_x")) == a.substr(0, a.find("key_b = ")) && x.substr(x.find("key_x") + 5) == a.substr(a.find("key_b = ") + 5), "ini_move rename: every other byte"); }
        }
        { // LF files, mixed line ends, [menu] last without a final newline: the line ends stay where they are
          CHECK(T("[a]\nx=1\n[menu]\nkey_a=A|@basic\nkey_b=B|@basic", "menu", SW, "key_a", "key_b") == "[a]\nx=1\n[menu]\nkey_b=B|@basic\nkey_a=A|@basic", "ini_move: the last line has no newline");
          CHECK(T("[menu]\nkey_a=A|@basic\r\nkey_b=B|@basic\nkey_c=C|@basic", "menu", SW, "key_a", "key_c") == "[menu]\nkey_c=C|@basic\r\nkey_b=B|@basic\nkey_a=A|@basic", "ini_move: mixed line ends");
          CHECK(T("[menu]\nkey_a=A|@basic", "menu", RN, "key_a", "key_z") == "[menu]\nkey_z=A|@basic" && T("[menu]\nkey_a=A|@basic", "menu", RN, "key_a", "key_z", "\"q;\"") == "[menu]\nkey_z=\"q;\"", "ini_move rename: the last line");
          // a key twice: iniparser has the last value at the first place; so has the result, with one line
          CHECK(T("[menu]\nkey_a=old|@basic\nkey_b=B|@basic\nkey_a=new|@basic ; c\n", "menu", SW, "key_a", "key_b") == "[menu]\nkey_b=B|@basic\nkey_a=new|@basic ; c\n", "ini_move swap: a key written twice '%s'", T("[menu]\nkey_a=old|@basic\nkey_b=B|@basic\nkey_a=new|@basic ; c\n", "menu", SW, "key_a", "key_b").c_str());
          CHECK(T("[menu]\nkey_a=old|@basic\nkey_b=B|@basic\nKEY_A=new|@basic", "menu", RN, "key_a", "key_x") == "[menu]\nkey_x=new|@basic\nkey_b=B|@basic\n", "ini_move rename: a key written twice");
          CHECK(T("[menu]\nkey_b=1\nkey_a=old\n[x]\n[menu]\nkey_a=new\n", "menu", SW, "key_a", "key_b") == "[menu]\nkey_a=new\nkey_b=1\n[x]\n[menu]\n", "ini_move swap: a section written twice");
          // names that begin alike are other keys; a commented-out line is no key
          CHECK(T("[menu]\nkey_d=1\nkey_dd=2\n;key_e=0\nkey_e=3\n", "menu", SW, "key_d", "key_e") == "[menu]\nkey_e=3\nkey_dd=2\n;key_e=0\nkey_d=1\n", "ini_move: key_d is not key_dd, a comment is not a key");
          CHECK(T(std::string("[menu]\nkey_a=1\0x\nkey_b=2\n", 24), "menu", SW, "key_a", "key_b") == std::string("[menu]\nkey_b=2\nkey_a=1\0x\n", 24), "ini_move: a NUL byte in the file does not cut it");
        }

        // through the page. picoConfig as boot loads the file: [menu] in file order, a repeated key at its first place
        auto boot = [&](const std::string& ini) {
          writefile(root + "/mzpico.ini", ini);
          picoConfig.clear();
          SectionConfig kv; std::string a, v; bool in = false;
          for (size_t p0 = 0; p0 < ini.size(); ) {
            size_t e = ini.find('\n', p0); if (e == std::string::npos) e = ini.size();
            const int t = form::ini_line(ini.data() + p0, ini.data() + e, a, v);
            if (t == 1) in = form::lower(a) == "menu";
            else if (t == 2 && in) { size_t i = 0; for (; i < kv.size(); i++) if (kv[i].first == form::lower(a)) break; if (i < kv.size()) kv[i].second = v; else kv.emplace_back(form::lower(a), v); }
            p0 = e + 1;
          }
          picoConfig.emplace_back("menu", kv);
        };
        // what a boot would load from the file now, as ram() prints it
        auto filed = [&]() { auto keep = picoConfig; boot(slurp()); std::string l = ram(); picoConfig = keep; return l; };
        auto keys = [&](const std::string& l) { std::string k; for (size_t i = 0; (i = l.find("key_", i)) != std::string::npos; i += 4) if (!i || l[i - 1] == ' ') k += l[i + 4]; return k; };
        auto move = [&](const char* key, bool up) { return set((std::string("menu=") + key).c_str(), form::ACT_NEXT, up ? "Move up" : "Move down"); };
        const std::string m3 = "; c\r\n[menu]\r\n; the first\r\nkey_b=Basic|@basic\r\nkey_e = \"Ex;plorer|@explorer\" ; quoted\r\n\r\n;key_1=My game|sd:/games/game.mzf\r\nkey_g=Game|sd:/g.mzf\r\n\r\n; SRAM memory card\r\n[sramdisk]\r\n\r\n[pico_mgr]\r\n";
        boot(m3);
        CHECK(ram() == "key_b=Basic|@basic key_e=Ex;plorer|@explorer key_g=Game|sd:/g.mzf ", "order: the start '%s'", ram().c_str());
        { auto e = rows("menu=key_e");
          CHECK(e.size() == 6 && str(e[0], 4) == "Menu entry E        2nd of 3" && e[4][0] == form::W_CHOICE && !(e[4][1] & form::F_LOCK) && !(e[5][1] & form::F_LOCK), "order: the entry page '%s'", e.size() ? str(e[0], 4).c_str() : "");
          auto f = field("menu=key_e", 3); CHECK(str(f, 40) == "Move up" && str(f, 136) == "Goes above: Basic" && str(f, 165) == "CR: one place up", "order: the up row says what it passes ('%s')", str(f, 136).c_str());
          f = field("menu=key_e", 4); CHECK(str(f, 40) == "Move down" && str(f, 136) == "Goes below: Game" && str(f, 165) == "CR: one place down", "order: the down row ('%s')", str(f, 136).c_str()); }
        { auto r = move("key_e", true);
          CHECK(r.size() && r[0] == 0 && r[1] == 3 && str(r, 2) == "Now 1st of 3", "move up: '%s' row %d", str(r, 2).c_str(), r.size() ? r[1] : -1);
          CHECK(slurp() == "; c\r\n[menu]\r\n; the first\r\nkey_e = \"Ex;plorer|@explorer\" ; quoted\r\nkey_b=Basic|@basic\r\n\r\n;key_1=My game|sd:/games/game.mzf\r\nkey_g=Game|sd:/g.mzf\r\n\r\n; SRAM memory card\r\n[sramdisk]\r\n\r\n[pico_mgr]\r\n", "move up: the file '%s'", slurp().c_str());
          CHECK(ram() == "key_e=Ex;plorer|@explorer key_b=Basic|@basic key_g=Game|sd:/g.mzf " && ram() == filed(), "move up: the menu's copy, as a boot would load it '%s'", ram().c_str());
          auto e = rows("menu=key_e"); CHECK(e.size() == 6 && str(e[0], 4) == "Menu entry E        1st of 3" && (e[4][1] & form::F_LOCK) && (e[4][1] & form::F_DIM) && !(e[5][1] & form::F_LOCK), "move up: the page follows, up is locked at the top");
          auto f = field("menu=key_e", 3); CHECK(str(f, 72) == "It is the first already", "move up: the lock text");
          const std::string before = slurp(), rb = ram();
          r = move("key_e", true); CHECK(r.size() && r[0] == 1 && str(r, 2) == "It is the first already" && slurp() == before && ram() == rb, "move up at the top: refused, nothing written");
          auto l2 = rows("Menu"); CHECK(l2.size() == 6 && str(l2[1], 4).rfind("E Ex;plorer", 0) == 0 && str(l2[2], 4).rfind("B Basic", 0) == 0, "move up: the list"); }
        { auto r = move("key_e", false); CHECK(r.size() && r[0] == 0 && r[1] == 4 && str(r, 2) == "Now 2nd of 3" && slurp() == m3, "move down: back to the file as it was ('%s')", str(r, 2).c_str());
          r = move("key_e", false); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Now 3rd of 3" && keys(ram()) == "bge" && ram() == filed(), "move down again: over the commented-out line and the blank ('%s')", str(r, 2).c_str());
          CHECK(has("key_g=Game|sd:/g.mzf\r\n\r\n;key_1=My game|sd:/games/game.mzf\r\nkey_e = \"Ex;plorer|@explorer\" ; quoted\r\n\r\n; SRAM memory card\r\n[sramdisk]"), "move down: comments and blanks stay where they were '%s'", slurp().c_str());
          const std::string before = slurp();
          r = move("key_e", false); CHECK(r.size() && r[0] == 1 && str(r, 2) == "It is the last already" && slurp() == before, "move down at the end: refused");
          // rewrite_ini's known quirk is untouched: a new key lands after the comment block that heads the next section
          set("Menu", form::ACT_SET, "+", "@basic");
          CHECK(has("; SRAM memory card\r\nkey_1=Basic|@basic\r\n[sramdisk]") && keys(ram()) == "bge1" && ram() == filed(), "after moves an added entry is the last, file and copy '%s'", ram().c_str());
          r = move("key_1", true); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Now 3rd of 4" && keys(ram()) == "bg1e" && ram() == filed() && has(";key_1=My game|sd:/games/game.mzf\r\nkey_1=Basic|@basic\r\n\r\n; SRAM memory card\r\nkey_e = \"Ex;plorer|@explorer\" ; quoted\r\n[sramdisk]"), "move: an entry from behind the comment block '%s'", slurp().c_str()); }
        { form(3, form::ACT_SET, "menu=key_e", "", "Move up", "x"); uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "order rows: CR only");
          form(3, form::ACT_DEFAULT, "menu=key_e", "", "Move up"); st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "order rows: no DEL");
          form(3, form::ACT_NEXT, "menu=key_nosuch", "", "Move up"); st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "order rows: an entry that is gone"); }
        // one entry: nowhere to go
        boot("[menu]\r\nkey_b=Basic|@basic\r\n");
        { auto e = rows("menu=key_b"); CHECK(e.size() == 6 && str(e[0], 4) == "Menu entry B        1st of 1" && (e[4][1] & form::F_LOCK) && (e[5][1] & form::F_LOCK), "order: one entry, both rows locked");
          auto r = move("key_b", true); CHECK(r.size() && r[0] == 1 && str(r, 2) == "It is the only entry", "order: one entry ('%s')", str(r, 2).c_str()); }

        // a key change keeps the place, the value's text and the line's comment
        boot(m3);
        { auto r = set("menu=key_e", form::ACT_SET, "Key", "x");
          CHECK(r.size() && r[0] == 0 && str(r, 2) == "Set: it is on key X now", "key change: '%s'", str(r, 2).c_str());
          CHECK(slurp() == "; c\r\n[menu]\r\n; the first\r\nkey_b=Basic|@basic\r\nkey_x = \"Ex;plorer|@explorer\" ; quoted\r\n\r\n;key_1=My game|sd:/games/game.mzf\r\nkey_g=Game|sd:/g.mzf\r\n\r\n; SRAM memory card\r\n[sramdisk]\r\n\r\n[pico_mgr]\r\n", "key change: the line where it stood '%s'", slurp().c_str());
          CHECK(ram() == "key_b=Basic|@basic key_x=Ex;plorer|@explorer key_g=Game|sd:/g.mzf " && ram() == filed(), "key change: the menu's copy keeps the place '%s'", ram().c_str());
          auto e = rows("menu=key_x"); CHECK(e.size() == 6 && str(e[0], 4) == "Menu entry X        2nd of 3", "key change: the new page is at the old place");
          r = set("menu=key_b", form::ACT_SET, "Key", "1"); CHECK(r.size() && r[0] == 0 && keys(ram()) == "1xg" && has("; the first\r\nkey_1=Basic|@basic\r\n") && has(";key_1=My game"), "key change: the first entry; a commented-out line of that name is no obstacle"); }
        // KEY_BX (a hand-written long key) to its own letter: the line's key is rewritten, lower case
        boot("[menu]\nKEY_BX=Mine|@basic\nkey_e=E|@explorer\n");
        { auto r = set("menu=key_bx", form::ACT_SET, "Key", "b"); CHECK(r.size() && r[0] == 0 && slurp() == "[menu]\nkey_b=Mine|@basic\nkey_e=E|@explorer\n" && ram() == "key_b=Mine|@basic key_e=E|@explorer ", "key change: a long key to its letter, LF file '%s'", slurp().c_str()); }

        // 13 entries: one walks from the top to the bottom and back; file and copy agree at every step
        { std::string ini = "; head\r\n[menu]\r\n"; for (int i = 0; i < 13; i++) ini += std::string("key_") + "abdeghijklnop"[i] + "=N" + std::to_string(i) + "|@basic\r\n"; ini += "\r\n[pico_mgr]\r\n";
          boot(ini);
          CHECK(keys(ram()) == "abdeghijklnop", "13 entries: the start '%s'", keys(ram()).c_str());
          bool ok = true; std::string last;
          for (int i = 0; i < 12; i++) { auto r = move("key_a", false); last = str(r, 2); ok = ok && r.size() && r[0] == 0 && ram() == filed() && slurp().size() == ini.size(); }
          CHECK(ok && last == "Now 13th of 13" && keys(ram()) == "bdeghijklnopa", "13 entries: the first walked to the end ('%s' %s)", last.c_str(), keys(ram()).c_str());
          { auto l13 = rows("Menu"); bool dim = false; for (size_t i = 1; i < 14 && i < l13.size(); i++) dim = dim || (l13[i][1] & form::F_DIM); CHECK(l13.size() == 16 && !dim && str(l13[13], 4).rfind("A N0", 0) == 0, "13 entries: all still shown"); }
          for (int i = 0; i < 12; i++) { auto r = move("key_a", true); last = str(r, 2); ok = ok && r.size() && r[0] == 0 && ram() == filed(); }
          CHECK(ok && last == "Now 1st of 13" && slurp() == ini, "13 entries: and back: the file as it was");
          { auto r = move("key_b", true); r = move("key_b", false); r = move("key_b", false); CHECK(str(r, 2) == "Now 3rd of 13" && keys(ram()) == "adbeghijklnop", "13 entries: ordinals ('%s')", str(r, 2).c_str()); } }
        // 14 entries: the 14th is not shown. Moving across that line changes what the menu shows - the answer says it
        { std::string ini = "[menu]\r\n"; for (int i = 0; i < 14; i++) ini += std::string("key_") + (char)('g' + i) + "=N|@basic\r\n";
          boot(ini);
          auto r = move("key_t", true);
          CHECK(r.size() && r[0] == 0 && str(r, 2) == "Now 13th: S is not shown" && keys(ram()) == "ghijklmnopqrts" && ram() == filed(), "14 entries: the 14th up - the 13th drops out, and it is said ('%s')", str(r, 2).c_str());
          auto l14 = rows("Menu"); CHECK(l14.size() == 17 && !(l14[13][1] & form::F_DIM) && (l14[14][1] & form::F_DIM) && l14[14][4] == 'S', "14 entries: the list shows which one is out");
          r = move("key_t", false); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Now 14th: not shown in menu" && keys(ram()) == "ghijklmnopqrst", "14 entries: the 13th down - it drops out itself ('%s')", str(r, 2).c_str());
          r = move("key_g", false); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Now 2nd of 14", "14 entries: a move among the shown ones is plain"); }
        // an entry the menu skips (no target) is a line like any other: it is passed, and changes nothing
        boot("[menu]\r\nkey_a=A|@basic\r\nkey_n=Nothing\r\nkey_b=B|@basic\r\n");
        { auto r = move("key_b", true); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Now 2nd of 3" && keys(ram()) == "abn" && ram() == filed(), "order: past an entry without a target ('%s')", str(r, 2).c_str());
          r = move("key_n", true); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Now 2nd of 3" && keys(ram()) == "anb", "order: an entry without a target moves too"); }
        // two entries on one key: the first one is started. A move that changes which is said
        boot("[menu]\r\nkey_d=One|@basic\r\nkey_dd=Two|@explorer\r\nkey_e=E|@basic\r\n");
        { auto r = move("key_dd", true); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Now 1st: it takes key D" && ram() == "key_dd=Two|@explorer key_d=One|@basic key_e=E|@basic " && ram() == filed(), "twins: the second up - it takes the key ('%s')", str(r, 2).c_str());
          auto f = field("Menu", 1); CHECK(str(f, 40) == "menu=key_d" && str(f, 165) == "Its key is taken: change it", "twins: the list says which one lost it");
          r = move("key_dd", false); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Now 2nd: its key is taken", "twins: and down again ('%s')", str(r, 2).c_str());
          r = move("key_dd", false); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Now 3rd of 3", "twins: past another entry is plain"); }
        // a key written twice in the file: one entry, at the first line's place with the last line's value
        boot("[menu]\r\nkey_a=old|@basic\r\nkey_b=B|@basic\r\nkey_a=new|@explorer\r\n");
        CHECK(ram() == "key_a=new|@explorer key_b=B|@basic ", "a key twice: as boot loads it '%s'", ram().c_str());
        { auto r = move("key_a", false); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Now 2nd of 2" && slurp() == "[menu]\r\nkey_b=B|@basic\r\nkey_a=new|@explorer\r\n" && ram() == "key_b=B|@basic key_a=new|@explorer ", "a key twice: moved as one entry '%s'", slurp().c_str()); }
        // a too-long entry cannot be edited here but can be moved: its line is not parsed
        boot("[menu]\r\nkey_a=A|@basic\r\nkey_l=" + std::string(70, 'v') + "|@basic\r\n");
        { auto r = move("key_l", true); CHECK(r.size() && r[0] == 0 && slurp() == "[menu]\r\nkey_l=" + std::string(70, 'v') + "|@basic\r\nkey_a=A|@basic\r\n", "order: a long entry moves whole"); }

        // a write that fails leaves the file and the menu's copy as they were
        boot(m3);
        for (int fault = 1; fault <= 5; fault++) {
          const std::string before = slurp(), rb = ram();
          ffstub_fault = fault;
          form(3, form::ACT_NEXT, "menu=key_e", "", "Move up"); uint8_t s4[4]; st4(s4);
          const bool err1 = (s4[0] & 0x80) && s4[2] == uc::errFATFS;
          form(3, form::ACT_SET, "menu=key_e", "", "Key", "x"); st4(s4);
          const bool err2 = (s4[0] & 0x80) && s4[2] == uc::errFATFS;
          ffstub_fault = 0;
          CHECK(err1 && err2 && slurp() == before && ram() == rb, "write fault %d: an error, file and copy unchanged (%d %d)", fault, err1, err2);
        }
        { auto r = move("key_e", true); CHECK(r.size() && r[0] == 0 && keys(ram()) == "ebg" && ram() == filed(), "after the faults a move works"); }
        // no loaded ini: the FatFS error, as SETCONFIG
        { const std::string keep = picoConfigPath; const std::string before = slurp(), rb = ram();
          writefile(root + "/big.ini", "[menu]\r\nkey_a=A|@basic\r\nkey_b=B|@basic\r\n;" + std::string(17000, 'x') + "\r\n");
          FIL tf; FILINFO ti;
          CHECK(ini_move::file(tf, ti, "sd:/big.ini", "menu", SW, "key_a", "key_b", nullptr) == FR_DENIED, "ini_move: a file above 16 KB is refused, as rewrite_ini does");
          CHECK(ini_move::file(tf, ti, "sd:/nosuch.ini", "menu", SW, "key_a", "key_b", nullptr) == FR_NO_FILE, "ini_move: no file");
          writefile(root + "/same.ini", "[menu]\r\nKEY_A=A|@basic\r\n");
          CHECK(ini_move::file(tf, ti, "sd:/same.ini", "menu", RN, "key_a", "KEY_A", nullptr) == FR_OK && ini_move::file(tf, ti, "sd:/same.ini", "menu", RN, "key_a", "key_b", "B|@basic") == FR_OK, "ini_move file: no change, then a rename with a value");
          { std::ifstream t(root + "/same.ini", std::ios::binary); std::string c((std::istreambuf_iterator<char>(t)), std::istreambuf_iterator<char>()); CHECK(c == "[menu]\r\nkey_b=B|@basic\r\n", "ini_move file: the result '%s'", c.c_str()); }
          remove((root + "/big.ini").c_str()); remove((root + "/same.ini").c_str());
          CHECK(slurp() == before && picoConfigPath == keep, "ini_move: the loaded ini untouched by these"); }
      }
      form(3, form::ACT_SET, "Menu", "", "nosuch", "x"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "Menu: unknown row"); }
      form(1, 0, "menu="); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "menu= without a key is no page"); }
      writefile(root + "/mzpico.ini", "[menu]\r\nkey_b=x\r\n");
      picoConfig.clear();
      cmd(uc::cmdCLOSE);
    }

    // --- 12m. FORM: the SRAM card's rows on its Devices sub-page (setup_page_sram.hpp, issue #43).
    // The rules per board class: forms_sram.cpp; here the page and its writes through
    // the real FORM command (the harness's @menu is 428 bytes: 300 of body)
    {
      auto form = [&](uint8_t op, uint8_t n, const char* page, const char* sec = "", const char* key = "", const char* val = "") {
        cmd(uc::cmdX_FORM); wr(op); wr(n); wstr(page); wstr(sec); wstr(key); wstr(val);
      };
      auto rows = [&](const char* page) {
        std::vector<std::string> recs;
        form(1, 0, page);
        for (int guard = 0; guard < 200; guard++) {
          cmd(uc::cmdSTSR); if (!(st() & 0x04)) break;
          std::vector<uint8_t> r(33); for (int i = 0; i < 33; i++) r[i] = rd();
          recs.push_back(std::string((const char*)r.data() + 4));
        }
        return recs;
      };
      auto out = [&](int n) { std::vector<uint8_t> r(n); uint8_t s[4]; st4(s); if (s[0] & 0x80) { r.clear(); return r; } for (int i = 0; i < n; i++) r[i] = rd(); return r; };
      auto str = [](const std::vector<uint8_t>& r, int off) { return std::string((const char*)r.data() + off); };
      auto slurp = [&]() { std::ifstream f(root + "/mzpico.ini", std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
      const char* PG = "dev=sramdisk";
      rdpage::rd_sim_ram_free = 100 * 1024;
      writefile(root + "/mzpico.ini", "[sramdisk]\r\n[pico_mgr]\r\n");
      auto pg = rows(PG);
      CHECK(pg.size() == 8 && pg[0] == "[sramdisk] SRAM card (boot)" && pg[1] == "Switched on        yes" && pg[2] == "Base port          0xF8" && pg[3] == "Boots at start     yes"
            && pg[4] == "Read only          yes" && pg[5] == "Copy into RAM      no" && pg[6] == "Size               300 B" && pg[7] == "All its settings...", "FORM dev=sramdisk rows (%zu)", pg.size());
      form(2, 2, PG); { auto f = out(194); CHECK(f.size() && f[0] == form::W_TOGGLE && f[2] == 1 && str(f, 8) == "sramdisk" && str(f, 40) == "allow_boot" && str(f, 136) == "Needed for the menu and EB", "FORM field: Boots at start ('%s')", f.size() ? str(f, 136).c_str() : ""); }
      form(2, 3, PG); { auto f = out(194); CHECK(f.size() && (f[1] & form::F_LOCK) && str(f, 40) == "read_only" && str(f, 72) == "First: Copy into RAM = yes", "FORM field: Read only, locked"); }
      form(2, 4, PG); { auto f = out(194); CHECK(f.size() && f[0] == form::W_TOGGLE && f[2] == 0 && str(f, 40) == "in_ram" && str(f, 136) == "RAM: needs 0K, has 100K", "FORM field: Copy into RAM ('%s')", f.size() ? str(f, 136).c_str() : ""); }
      form(2, 5, PG); { auto f = out(194); CHECK(f.size() && f[0] == form::W_NUMBER && (f[1] & form::F_LOCK) && str(f, 40) == "size" && str(f, 72) == "The image sets the size", "FORM field: Size, locked"); }
      form(2, 6, PG); { auto f = out(194); CHECK(f.size() && f[0] == form::W_LINK && str(f, 40) == "=sramdisk", "FORM field: the link is last"); }
      form(2, 7, PG); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM field: no eighth row"); }
      // the RAM copy, then writable: two keys, each lands on its row
      form(3, form::ACT_NEXT, PG, "sramdisk", "in_ram");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 4 && str(r, 2) == "Set. Next: Read only = no" && slurp() == "[sramdisk]\r\nin_ram=true\r\n[pico_mgr]\r\n", "FORM sramdisk: in_ram ('%s')", slurp().c_str()); }
      form(3, form::ACT_NEXT, PG, "sramdisk", "read_only");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 3 && str(r, 2) == "Set: save+restart on Exit" && slurp() == "[sramdisk]\r\nin_ram=true\r\nread_only=false\r\n[pico_mgr]\r\n", "FORM sramdisk: read_only ('%s')", slurp().c_str()); }
      { auto l = rows(PG); CHECK(l.size() == 8 && l[4] == "Read only          no" && l[5] == "Copy into RAM      yes", "FORM sramdisk: the rows after"); }
      // the card that runs holds its copy: it counts as free for the next boot
      srpage::sr_sim_ram_held = 436;
      form(2, 4, PG); { auto f = out(194); CHECK(f.size() && f[2] == 1 && (f[1] & form::F_SET) && str(f, 136) == "RAM: needs 0K, has 100K" && str(f, 165) == "Applies after a restart", "FORM field: Copy into RAM, on ('%s')", f.size() ? str(f, 136).c_str() : ""); }
      srpage::sr_sim_ram_held = 0;
      // not booting would lock the user out of the menu: refused, nothing written
      { const std::string before = slurp();
        form(3, form::ACT_NEXT, PG, "sramdisk", "allow_boot");
        { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Without it: no menu, no EB" && slurp() == before, "FORM sramdisk: allow_boot off refused ('%s')", r.size() ? str(r, 2).c_str() : ""); } }
      // an ini that has it (edited by hand): shown, and CR or DEL switches it back on
      writefile(root + "/mzpico.ini", "[sramdisk]\r\nin_ram=true\r\nread_only=false\r\nallow_boot=false\r\n[pico_mgr]\r\n");
      { auto l = rows(PG); CHECK(l.size() == 8 && l[3] == "Boots at start     no", "FORM sramdisk: allow_boot=false shown"); }
      form(2, 2, PG); { auto f = out(194); CHECK(f.size() && f[2] == 0 && (f[1] & form::F_SET) && str(f, 136) == "OFF: no menu, no EB!" && str(f, 165) == "CR switches it back on", "FORM field: Boots at start, off"); }
      form(3, form::ACT_NEXT, PG, "sramdisk", "allow_boot");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 2 && str(r, 2) == "Set: save+restart on Exit" && slurp() == "[sramdisk]\r\nin_ram=true\r\nread_only=false\r\n[pico_mgr]\r\n", "FORM sramdisk: CR switches it back on ('%s')", slurp().c_str()); }
      writefile(root + "/mzpico.ini", "[sramdisk]\r\nin_ram=true\r\nread_only=false\r\nallow_boot=false\r\n[pico_mgr]\r\n");
      form(3, form::ACT_DEFAULT, PG, "sramdisk", "allow_boot");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 2 && slurp() == "[sramdisk]\r\nin_ram=true\r\nread_only=false\r\n[pico_mgr]\r\n", "FORM sramdisk: DEL switches it back on ('%s')", slurp().c_str()); }
      // Options stays the override: it writes the key
      form(3, form::ACT_NEXT, "=sramdisk", "sramdisk", "allow_boot");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("allow_boot=false") != std::string::npos, "FORM =sramdisk: Options still writes allow_boot"); }
      form(3, form::ACT_DEFAULT, PG, "sramdisk", "allow_boot"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp() == "[sramdisk]\r\nin_ram=true\r\nread_only=false\r\n[pico_mgr]\r\n", "FORM sramdisk: and back"); }
      // refusals write nothing
      { const std::string before = slurp();
        form(3, form::ACT_SET, PG, "sramdisk", "size", "32768"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "The image sets the size" && slurp() == before, "FORM sramdisk: no size"); }
        form(3, form::ACT_NEXT, PG, "sramdisk", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Needed for the menu" && slurp() == before, "FORM sramdisk: its switch is still the Devices page's"); }
        form(3, form::ACT_NEXT, PG, "sramdisk", "image"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM && slurp() == before, "FORM sramdisk: no image row here"); }
        form(3, form::ACT_NEXT, "dev=pico_mgr", "pico_mgr", "in_ram"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM && slurp() == before, "FORM: in_ram on another device's page"); } }
      // the copy goes: read_only=false stays in the file, counts for nothing, and DEL takes it out
      form(3, form::ACT_NEXT, PG, "sramdisk", "in_ram"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 4 && slurp() == "[sramdisk]\r\nread_only=false\r\n[pico_mgr]\r\n", "FORM sramdisk: in_ram off ('%s')", slurp().c_str()); }
      { auto l = rows(PG); CHECK(l.size() == 8 && l[4] == "Read only          yes" && l[5] == "Copy into RAM      no", "FORM sramdisk: read only again"); }
      form(3, form::ACT_NEXT, PG, "sramdisk", "read_only"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "First: Copy into RAM = yes", "FORM sramdisk: read_only does nothing without the copy"); }
      form(3, form::ACT_DEFAULT, PG, "sramdisk", "read_only"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 3 && slurp() == "[sramdisk]\r\n[pico_mgr]\r\n", "FORM sramdisk: DEL read_only ('%s')", slurp().c_str()); }
      // an image file on the card: its length is the size
      writefile(root + "/game.mzf", std::string(128 + 5000, '\0'));
      writefile(root + "/mzpico.ini", "[sramdisk]\r\nimage=sd:/game.mzf\r\n[pico_mgr]\r\n");
      { auto l = rows(PG); CHECK(l.size() == 8 && l[4] == "Read only          yes" && l[5] == "Copy into RAM      no" && l[6] == "Size               5000 B", "FORM sramdisk: a file image ('%s')", l.size() > 6 ? l[6].c_str() : ""); }
      form(3, form::ACT_NEXT, PG, "sramdisk", "in_ram"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Only for @menu and @explorer", "FORM sramdisk: no RAM copy of a file"); }
      // the other devices' pages are as they were
      { auto l = rows("dev=pico_mgr"); CHECK(l.size() == 4 && l[3] == "All its settings...", "FORM dev=pico_mgr: three rows (%zu)", l.size()); }
      rdpage::rd_sim_ram_free = 0;
      writefile(root + "/mzpico.ini", "[menu]\r\nkey_b=x\r\n");
      cmd(uc::cmdCLOSE);
    }

    // --- 12g. AUDIOSET section ctrl value: a sound device's level at run time
    {
        struct FakeSnd : MZDevice {
            int ctrl = -1, value = -1;
            int init() override { return 0; } int isInterrupt() override { return 0; } bool needsExwait() const override { return false; }
            std::vector<uint8_t> getReadPorts() const override { return {}; } std::vector<uint8_t> getWritePorts() const override { return {}; }
            int readConfig(dictionary*) override { return 0; } int flush() override { return 0; }
            int setAudioLevel(uint8_t c, uint8_t v) override { if (c > 4) return -1; ctrl = c; value = v; return 0; }
            void devID_set(const char* id) { devID = id; }
        };
        static FakeSnd snd;
        snd.devID_set("psg");
        MZDeviceManager::candidate = &snd;
        cmd(uc::cmdX_AUDIOSET); wstr("psg"); wr(2); wr(75); st_is(0x00, uc::cmdX_AUDIOSET, 0x00, 0x00, "AUDIOSET psg");
        CHECK(snd.ctrl == 2 && snd.value == 75, "AUDIOSET reached the device (%d %d)", snd.ctrl, snd.value);
        cmd(uc::cmdX_AUDIOSET); wstr("psg"); wr(9); wr(10); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errBAD_PARAM, "AUDIOSET unknown control"); }
        cmd(uc::cmdX_AUDIOSET); wstr("ctc"); wr(0); wr(10); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errNO_FILE, "AUDIOSET no such device"); }
        // iniparser lowercases section names: [PSG] in the ini is devID psg
        cmd(uc::cmdX_AUDIOSET); wstr("PSG"); wr(0); wr(40); st_is(0x00, uc::cmdX_AUDIOSET, 0x00, 0x00, "AUDIOSET section name case-insensitive");
        CHECK(snd.ctrl == 0 && snd.value == 40, "AUDIOSET PSG reached psg (%d %d)", snd.ctrl, snd.value);
        snd.Disable();                  // enabled=false, other board, or skipped for RAM
        cmd(uc::cmdX_AUDIOSET); wstr("psg"); wr(0); wr(10); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errNO_FILE, "AUDIOSET disabled device -> no device"); }
        MZDeviceManager::candidate = nullptr;
    }

    // --- 12k. The Drives page (issue #28, setup_page_drives.hpp): rows from the
    // ini and the running drives, and SET = the ini AND the running device
    // (setup_drives_live.cpp against the device stubs of stubs/device.hpp)
    {
      auto form = [&](uint8_t op, uint8_t n, const char* page, const char* sec = "", const char* key = "", const char* val = "") {
        cmd(uc::cmdX_FORM); wr(op); wr(n); wstr(page); wstr(sec); wstr(key); wstr(val);
      };
      auto rows = [&](const char* page) {
        std::vector<std::vector<uint8_t>> recs;
        form(1, 0, page);
        for (int guard = 0; guard < 200; guard++) {
          cmd(uc::cmdSTSR); if (!(st() & 0x04)) break;
          std::vector<uint8_t> r(33); for (int i = 0; i < 33; i++) r[i] = rd(); recs.push_back(r);
        }
        return recs;
      };
      auto out = [&](int n) { std::vector<uint8_t> r(n); uint8_t s[4]; st4(s); if (s[0] & 0x80) { r.clear(); return r; } for (int i = 0; i < n; i++) r[i] = rd(); return r; };
      auto str = [](const std::vector<uint8_t>& r, int off) { return r.size() ? std::string((const char*)r.data() + off) : std::string("(error)"); };
      auto slurp = [&]() { std::ifstream f(root + "/mzpico.ini", std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
      auto has = [&](const char* t) { return slurp().find(t) != std::string::npos; };
      auto field = [&](const char* page, uint8_t i) { form(2, i, page); return out(194); };
      auto set = [&](const char* page, uint8_t act, const char* sec, const char* key, const char* val = "") { form(3, act, page, sec, key, val); return out(63); };
      auto bad = [&]() { uint8_t s4[4]; st4(s4); return (s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM; };
      system(("mkdir -p " + root + "/cpm").c_str());
      writefile(root + "/games/b.dsk", "dsk");
      writefile(root + "/games/q.mzq", "mzq");

      // the state a boot leaves: drive 1 holds the ini's image
      fdcdev = FDCDevice(); qddev = QDDevice();
      writefile(root + "/mzpico.ini", "[sramdisk]\r\n[pico_mgr]\r\n[fdc]\r\nimage_disk1=sd:/games/a.dsk\r\n[qd]\r\n");
      fdcdev.setDriveConfig(0, "sd:/games/a.dsk", 0, false); fdcdev.setDriveContent(0, "sd:/games/a.dsk");
      auto dr = rows("Drives");
      CHECK(dr.size() == 6 && (dr[0][1] & form::PF_LIST) && str(dr[0], 4) == "Drive      Disk or folder", "Drives: 4 floppies and the QD (%zu)", dr.size());
      CHECK(dr.size() == 6 && str(dr[1], 4) == "Floppy 1   a.dsk" && dr[1][0] == form::W_LINK && !(dr[1][1] & form::F_DIM) && str(dr[2], 4) == "Floppy 2   empty" && (dr[2][1] & form::F_DIM)
            && str(dr[4], 4) == "Floppy 4   empty" && str(dr[5], 4) == "Quick Disk empty", "Drives rows: '%s' '%s' '%s'", str(dr[1], 4).c_str(), str(dr[2], 4).c_str(), str(dr[5], 4).c_str());
      { auto f = field("Drives", 0); CHECK(str(f, 40) == "drv=1fdc" && str(f, 8) == "fdc" && str(f, 136) == "= sd:/games/a.dsk" && str(f, 165) == "CR: disk, format, protect", "Drives field: a floppy ('%s' '%s')", str(f, 136).c_str(), str(f, 165).c_str()); }
      { auto f = field("Drives", 4); CHECK(str(f, 40) == "drv=0qd" && str(f, 8) == "qd" && str(f, 136) == "Nothing in the drive" && str(f, 165) == "CR: disk, write protect", "Drives field: the QD"); }
      auto d1 = rows("drv=1fdc");
      CHECK(d1.size() == 4 && str(d1[0], 4) == "Floppy 1 [fdc]" && str(d1[1], 4) == "Disk          a.dsk" && d1[1][0] == form::W_FILE && (d1[1][1] & form::F_LIVE) && (d1[1][1] & form::F_SET)
            && str(d1[2], 4) == "Folder format auto" && d1[2][0] == form::W_CHOICE && (d1[2][1] & form::F_DIM) && str(d1[3], 4) == "Write protect no" && d1[3][0] == form::W_TOGGLE && d1[3][3] == 0, "drv=1fdc rows (%zu)", d1.size());
      { auto f = field("drv=1fdc", 0); CHECK(f.size() && f[3] == pick::A_DSK_DIR && str(f, 40) == "image_disk1" && str(f, 72) == "sd:/games/a.dsk" && str(f, 165) == "CR: pick it   DEL: empty", "drv=1fdc: the disk row is a picker row for DSK or a folder"); }
      { auto f = field("drv=1fdc", 1); CHECK(str(f, 40) == "fs_disk1" && str(f, 136) == "Only matters for a folder", "drv=1fdc: the format row with an image in the drive"); }
      auto dq = rows("drv=0qd");
      CHECK(dq.size() == 3 && str(dq[0], 4) == "Quick Disk [qd]" && str(dq[1], 4) == "Disk          empty" && (dq[1][1] & form::F_DIM) && !(dq[1][1] & form::F_SET) && str(dq[2], 4) == "Write protect no", "drv=0qd rows (%zu)", dq.size());
      { auto f = field("drv=0qd", 0); CHECK(f.size() && f[3] == pick::A_MZQ_DIR && str(f, 40) == "image", "drv=0qd: MZQ or a folder"); }
      form(1, 0, "drv=5fdc"); CHECK(bad(), "drv=: no drive 5");
      form(1, 0, "drv=0fdc"); CHECK(bad(), "drv=: drive 0 is the Quick Disk's");
      form(1, 0, "drv=1qd"); CHECK(bad(), "drv=: a QD has one drive");
      form(1, 0, "drv=1psg"); CHECK(bad(), "drv=: not a drive controller");

      // a folder picked for drive 2: in the ini, in the drive, and what a reset reverts to
      { auto r = set("drv=2fdc", form::ACT_SET, "fdc", "image_disk2", "sd:/games");
        CHECK(r.size() && r[0] == 0 && r[1] == 0 && str(r, 2) == "It is in the drive now" && has("image_disk2=sd:/games\r\n"), "Drives set: a folder ('%s')", str(r, 2).c_str());
        CHECK(fdcdev.mounted[1] == "sd:/games" && fdcdev.cfg[1] == "sd:/games" && fdcdev.dir[1], "Drives set: mounted and recorded for the reset ('%s' '%s')", fdcdev.mounted[1].c_str(), fdcdev.cfg[1].c_str());
        fdcdev.softReset();
        CHECK(fdcdev.mounted[0] == "sd:/games/a.dsk" && fdcdev.mounted[1] == "sd:/games", "Drives set: a Z80 reset keeps it"); }
      { auto l = rows("Drives"); CHECK(l.size() == 6 && str(l[2], 4) == "Floppy 2   games/" && !(l[2][1] & form::F_DIM), "Drives row: a folder ('%s')", l.size() > 2 ? str(l[2], 4).c_str() : ""); }
      { auto l = rows("drv=2fdc"); CHECK(l.size() == 4 && str(l[1], 4) == "Disk          games/" && str(l[2], 4) == "Folder format auto: BASIC", "drv=2fdc: what auto found ('%s')", l.size() > 2 ? str(l[2], 4).c_str() : ""); }
      // the folder format: the folder is mounted again in it
      { const int m = fdcdev.mounts;
        auto r = set("drv=2fdc", form::ACT_NEXT, "fdc", "fs_disk2");
        CHECK(r.size() && r[0] == 0 && r[1] == 1 && str(r, 2) == "Shown as BASIC now" && has("fs_disk2=basic\r\n") && fdcdev.fs_cfg[1] == 1 && fdcdev.mounts == m + 1, "Drives fs: basic ('%s')", str(r, 2).c_str());
        r = set("drv=2fdc", form::ACT_NEXT, "fdc", "fs_disk2");
        CHECK(r.size() && str(r, 2) == "Shown as CP/M now" && has("fs_disk2=cpm\r\n") && fdcdev.fs_cfg[1] == 2 && fdcdev.fs_now[1] == 2 && fdcdev.mounted[1] == "sd:/games" && fdcdev.mounts == m + 2, "Drives fs: cpm, mounted again ('%s')", str(r, 2).c_str());
        { auto l = rows("drv=2fdc"); CHECK(l.size() == 4 && str(l[2], 4) == "Folder format CP/M" && (l[2][1] & form::F_SET), "drv=2fdc: the format row"); }
        r = set("drv=2fdc", form::ACT_NEXT, "fdc", "fs_disk2");
        CHECK(r.size() && r[0] == 0 && !has("fs_disk2") && fdcdev.fs_cfg[1] == 0 && fdcdev.fs_now[1] == 1, "Drives fs: auto = the key omitted");
        // with an image in the drive nothing is mounted again
        r = set("drv=1fdc", form::ACT_NEXT, "fdc", "fs_disk1");
        CHECK(r.size() && str(r, 2) == "Set. Used for a folder" && has("fs_disk1=basic\r\n") && fdcdev.fs_cfg[0] == 1 && fdcdev.mounts == m + 3, "Drives fs: an image stays as it is ('%s')", str(r, 2).c_str());
        r = set("drv=1fdc", form::ACT_DEFAULT, "fdc", "fs_disk1");
        CHECK(r.size() && r[0] == 0 && !has("fs_disk1") && fdcdev.fs_cfg[0] == 0, "Drives fs: DEL"); }
      // one folder, one image: in one drive only
      { const std::string before = slurp(); const int m = fdcdev.mounts;
        auto r = set("drv=3fdc", form::ACT_SET, "fdc", "image_disk3", "sd:/games/");
        CHECK(r.size() && r[0] == 1 && str(r, 2) == "Already in Floppy 2", "Drives: a folder in a second drive is refused ('%s')", str(r, 2).c_str());
        r = set("drv=4fdc", form::ACT_SET, "fdc", "image_disk4", "SD:/Games/A.DSK");
        CHECK(r.size() && r[0] == 1 && str(r, 2) == "Already in Floppy 1", "Drives: an image in a second drive is refused ('%s')", str(r, 2).c_str());
        r = set("drv=0qd", form::ACT_SET, "qd", "image", "sd:/games");
        CHECK(r.size() && r[0] == 1 && str(r, 2) == "Already in Floppy 2", "Drives: the QD does not share a floppy's folder ('%s')", str(r, 2).c_str());
        // what the explorer's F3 put into a drive counts too
        fdcdev.setDriveContent(3, "sd:/sub");
        r = set("drv=3fdc", form::ACT_SET, "fdc", "image_disk3", "sd:/sub");
        CHECK(r.size() && r[0] == 1 && str(r, 2) == "Already in Floppy 4", "Drives: a session mount is in the way too ('%s')", str(r, 2).c_str());
        CHECK(slurp() == before && fdcdev.mounts == m + 1 && fdcdev.mounted[2].empty(), "Drives: a refusal writes and mounts nothing");
        // the same value again is no clash with itself
        r = set("drv=2fdc", form::ACT_SET, "fdc", "image_disk2", "sd:/games");
        CHECK(r.size() && r[0] == 0, "Drives: a drive's own content is not in its way"); }
      // a session mount shows as what it is, and a pick ends it
      { auto l = rows("Drives"); auto f = field("Drives", 3);
        CHECK(l.size() == 6 && str(l[4], 4) == "Floppy 4   sub/" && str(f, 136) == "= sd:/sub" && str(f, 165) == "Until reset. ini: empty", "Drives: an explorer mount ('%s' '%s')", l.size() > 4 ? str(l[4], 4).c_str() : "", str(f, 165).c_str());
        auto e = field("drv=4fdc", 0);
        CHECK(e.size() && (e[1] & form::F_SET) && str(e, 72).empty() && str(e, 165) == "Until reset. ini: empty", "drv=4fdc: any pick is a change, DEL empties");
        auto r = set("drv=4fdc", form::ACT_SET, "fdc", "image_disk4", "sd:/games/b.dsk");
        CHECK(r.size() && r[0] == 0 && fdcdev.mounted[3] == "sd:/games/b.dsk" && fdcdev.cfg[3] == "sd:/games/b.dsk" && has("image_disk4=sd:/games/b.dsk\r\n"), "Drives set over a session mount");
        fdcdev.softReset();
        CHECK(fdcdev.mounted[3] == "sd:/games/b.dsk", "Drives set over a session mount survives the reset");
        f = field("Drives", 3); CHECK(str(f, 165) == "CR: disk, format, protect", "Drives: saved, no note"); }
      // write protection: at once, without touching the disk
      { const int m = fdcdev.mounts;
        auto r = set("drv=1fdc", form::ACT_NEXT, "fdc", "write_protected1");
        CHECK(r.size() && r[0] == 0 && r[1] == 2 && str(r, 2) == "Protected now" && has("write_protected1=true\r\n") && fdcdev.wp[0] && !fdcdev.wp[1] && fdcdev.mounts == m, "Drives wp: on ('%s')", str(r, 2).c_str());
        { auto l = rows("Drives"); auto s = rows("drv=1fdc"); CHECK(l.size() == 6 && str(l[1], 4) == "Floppy 1   a.dsk        prot" && s.size() == 4 && str(s[3], 4) == "Write protect yes" && s[3][3] == 1 && (s[3][1] & form::F_SET), "Drives wp: shown ('%s')", l.size() > 1 ? str(l[1], 4).c_str() : ""); }
        r = set("drv=1fdc", form::ACT_NEXT, "fdc", "write_protected1");
        CHECK(r.size() && str(r, 2) == "Writable now" && !has("write_protected") && !fdcdev.wp[0] && fdcdev.cfg[0] == "sd:/games/a.dsk" && fdcdev.mounted[0] == "sd:/games/a.dsk", "Drives wp: off = the key omitted ('%s')", str(r, 2).c_str()); }
      // the all-drives write_protected is the default of every drive
      { writefile(root + "/mzpico.ini", "[fdc]\r\nwrite_protected=yes\r\nimage_disk1=sd:/games/a.dsk\r\nimage_disk2=sd:/games\r\nimage_disk4=sd:/games/b.dsk\r\n[qd]\r\n");
        auto s = rows("drv=1fdc"); auto f = field("drv=1fdc", 2);
        CHECK(s.size() == 4 && str(s[3], 4) == "Write protect yes" && !(s[3][1] & form::F_SET) && str(f, 136) == "All drives are protected", "Drives wp: the all-drives default");
        auto r = set("drv=1fdc", form::ACT_NEXT, "fdc", "write_protected1");
        CHECK(r.size() && r[0] == 0 && has("write_protected1=false\r\n") && has("write_protected=yes\r\n") && !fdcdev.wp[0], "Drives wp: one drive writable against the default");
        r = set("drv=1fdc", form::ACT_NEXT, "fdc", "write_protected1");
        CHECK(r.size() && r[0] == 0 && !has("write_protected1") && fdcdev.wp[0], "Drives wp: back to the default, the key goes");
        set("drv=1fdc", form::ACT_NEXT, "fdc", "write_protected1");
        r = set("drv=1fdc", form::ACT_DEFAULT, "fdc", "write_protected1");
        CHECK(r.size() && r[0] == 0 && !has("write_protected1") && fdcdev.wp[0], "Drives wp: DEL = the default"); }
      // DEL on the disk row: empty, in the file and in the drive
      { auto r = set("drv=1fdc", form::ACT_DEFAULT, "fdc", "image_disk1");
        CHECK(r.size() && r[0] == 0 && r[1] == 0 && str(r, 2) == "The drive is empty now" && !has("image_disk1") && fdcdev.mounted[0].empty() && fdcdev.cfg[0].empty(), "Drives DEL: empty ('%s')", str(r, 2).c_str());
        fdcdev.softReset(); CHECK(fdcdev.mounted[0].empty(), "Drives DEL: empty after a reset too");
        auto e = field("drv=1fdc", 0); CHECK(e.size() && !(e[1] & form::F_SET) && (e[1] & form::F_DIM), "drv=1fdc: nothing left to DEL");
        // the picker's DEL arrives as an empty value
        r = set("drv=4fdc", form::ACT_SET, "fdc", "image_disk4", "");
        CHECK(r.size() && r[0] == 0 && !has("image_disk4") && fdcdev.mounted[3].empty() && fdcdev.cfg[3].empty(), "Drives set: an empty value empties"); }
      // a mount that fails: the file has it, the drive is empty, the user is told
      { system(("mkdir -p " + root + "/big").c_str());
        fdcdev.fail = "sd:/big";
        auto r = set("drv=3fdc", form::ACT_SET, "fdc", "image_disk3", "sd:/big");
        CHECK(r.size() && r[0] == 0 && str(r, 2) == "Set, no RAM to mount it" && has("image_disk3=sd:/big\r\n") && fdcdev.mounted[2].empty() && fdcdev.cfg[2] == "sd:/big", "Drives: a folder that does not fit the RAM ('%s')", str(r, 2).c_str());
        auto l = rows("Drives"); auto f = field("Drives", 2);
        CHECK(l.size() == 6 && str(l[3], 4) == "Floppy 3   empty" && str(f, 165) == "Not mounted. ini: big", "Drives: the row shows the empty drive ('%s')", str(f, 165).c_str());
        fdcdev.fail = "sd:/nofile.dsk";
        r = set("drv=3fdc", form::ACT_SET, "fdc", "image_disk3", "sd:/nofile.dsk");
        CHECK(r.size() && r[0] == 0 && str(r, 2) == "Set, but it did not open" && fdcdev.mounted[2].empty(), "Drives: an image that does not open ('%s')", str(r, 2).c_str());
        fdcdev.fail.clear();
        set("drv=3fdc", form::ACT_DEFAULT, "fdc", "image_disk3"); }
      // the Quick Disk
      { auto r = set("drv=0qd", form::ACT_SET, "qd", "image", "sd:/games/q.mzq");
        CHECK(r.size() && r[0] == 0 && r[1] == 0 && str(r, 2) == "It is in the drive now" && has("[qd]\r\nimage=sd:/games/q.mzq\r\n") && qddev.path == "sd:/games/q.mzq" && qddev.cfg == "sd:/games/q.mzq", "Drives QD: an image ('%s')", str(r, 2).c_str());
        { auto l = rows("Drives"); CHECK(l.size() == 6 && str(l[5], 4) == "Quick Disk q.mzq", "Drives QD row ('%s')", l.size() > 5 ? str(l[5], 4).c_str() : ""); }
        const int o = qddev.opens;
        r = set("drv=0qd", form::ACT_NEXT, "qd", "write_protected");
        CHECK(r.size() && r[0] == 0 && r[1] == 1 && str(r, 2) == "Protected now" && has("write_protected=true\r\n") && qddev.wp && qddev.opens == o + 1 && qddev.path == "sd:/games/q.mzq", "Drives QD: protected, opened again");
        r = set("drv=0qd", form::ACT_NEXT, "qd", "write_protected");
        CHECK(r.size() && r[0] == 0 && !has("[qd]\r\nimage=sd:/games/q.mzq\r\nwrite_protected") && !qddev.wp, "Drives QD: writable again");
        r = set("drv=0qd", form::ACT_SET, "qd", "image", "sd:/cpm");
        CHECK(r.size() && r[0] == 0 && qddev.path == "sd:/cpm" && qddev.cfg == "sd:/cpm", "Drives QD: a folder");
        { auto l = rows("Drives"); CHECK(l.size() == 6 && str(l[5], 4) == "Quick Disk cpm/", "Drives QD folder row"); }
        r = set("drv=2fdc", form::ACT_SET, "fdc", "image_disk2", "sd:/cpm");
        CHECK(r.size() && r[0] == 1 && str(r, 2) == "Already in Quick Disk", "Drives: a floppy does not share the QD's folder ('%s')", str(r, 2).c_str());
        qddev.softReset(); CHECK(qddev.path == "sd:/cpm", "Drives QD: a reset keeps it");
        qddev.fail = "sd:/games/b.dsk";
        r = set("drv=0qd", form::ACT_SET, "qd", "image", "sd:/games/b.dsk");
        CHECK(r.size() && r[0] == 0 && str(r, 2) == "Set, but it did not open" && !qddev.hasDisk(), "Drives QD: a disk that does not open");
        { auto l = rows("Drives"); auto f = field("Drives", 4); CHECK(l.size() == 6 && str(l[5], 4) == "Quick Disk empty" && str(f, 165) == "Not mounted. ini: b.dsk", "Drives QD: shown empty"); }
        qddev.fail.clear();
        r = set("drv=0qd", form::ACT_DEFAULT, "qd", "image");
        CHECK(r.size() && r[0] == 0 && str(r, 2) == "The drive is empty now" && qddev.path.empty() && qddev.cfg.empty() && !has("[qd]\r\nimage"), "Drives QD: DEL"); }
      // keys of other rows, other acts
      form(3, form::ACT_SET, "drv=1fdc", "fdc", "base_port", "0x10"); CHECK(bad(), "Drives: only the drive's own keys");
      form(3, form::ACT_SET, "drv=1fdc", "fdc", "image_disk2", "sd:/x.dsk"); CHECK(bad(), "Drives: not another drive's key");
      form(3, form::ACT_NEXT, "drv=1fdc", "fdc", "image_disk1"); CHECK(bad(), "Drives: a disk is not stepped");
      form(3, form::ACT_SET, "Drives", "fdc", "image_disk1", "sd:/x.dsk"); CHECK(bad(), "Drives: the list itself sets nothing");
      { auto r = set("drv=1fdc", form::ACT_SET, "fdc", "image_disk1", (std::string("sd:/") + std::string(70, 'p')).c_str());
        CHECK(r.size() && r[0] == 1 && str(r, 2) == "The path is too long" && fdcdev.mounted[0].empty(), "Drives: a path no editor row holds"); }

      // a controller that is off or not there: one row, the way to its switch
      { writefile(root + "/mzpico.ini", "[sramdisk]\r\n[pico_mgr]\r\n[fdc]\r\nenabled=false\r\nimage_disk1=sd:/games/a.dsk\r\n");
        auto l = rows("Drives");
        CHECK(l.size() == 3 && str(l[1], 4) == "Floppy drives: off" && l[1][0] == form::W_LINK && (l[1][1] & form::F_DIM) && str(l[2], 4) == "Quick Disk: off", "Drives: off and absent (%zu)", l.size());
        auto f = field("Drives", 0); auto q = field("Drives", 1);
        CHECK(str(f, 40) == "dev=fdc" && str(f, 165) == "CR: its switch (Devices)" && str(q, 40) == "dev=qd" && str(q, 8) == "qd", "Drives: the rows lead to the Devices page");
        auto dv = rows("dev=qd"); CHECK(dv.size() >= 2 && str(dv[1], 4) == "Switched on        no", "Drives: and that page is there for an absent device");
        form(1, 0, "drv=1fdc"); CHECK(bad(), "drv=: a controller that is off has no drive pages");
        form(3, form::ACT_SET, "drv=1fdc", "fdc", "image_disk1", "sd:/games/b.dsk"); CHECK(bad() && !has("b.dsk") && fdcdev.mounted[0].empty(), "Drives: nothing is set for a controller that is off");
        form(3, form::ACT_SET, "drv=0qd", "qd", "image", "sd:/games/q.mzq"); CHECK(bad() && !has("[qd]"), "Drives: no device is created on the quiet"); }
      // a controller that does not run (switched on since the start, or no RAM
      // for it at boot), and a second one: the ini is edited, "after a restart"
      { writefile(root + "/mzpico.ini", "[fdc]\r\nimage_disk1=sd:/games/a.dsk\r\n[FDC2]\r\nbase_port=0xB8\r\nimage_disk3=sd:/cpm/\r\nwrite_protected=1\r\n[qd]\r\n[qd2]\r\nenabled=0\r\n");
        FDCDevice* f0 = fdc; fdc = nullptr;
        auto l = rows("Drives");
        CHECK(l.size() == 11 && str(l[1], 4) == "Floppy 1   a.dsk" && str(l[5], 4) == "FDC2 #1    empty" && str(l[7], 4) == "FDC2 #3    cpm/         prot" && str(l[9], 4) == "Quick Disk empty"
              && str(l[10], 4) == "Quick Disk 2: off", "Drives: two controllers (%zu) '%s' '%s'", l.size(), l.size() > 7 ? str(l[7], 4).c_str() : "", l.size() > 10 ? str(l[10], 4).c_str() : "");
        auto f = field("Drives", 0); auto g = field("Drives", 6); auto q2 = field("Drives", 9);
        CHECK(str(f, 165) == "Not running: after a restart" && str(g, 40) == "drv=3FDC2" && str(g, 8) == "FDC2" && str(q2, 40) == "dev=qd2", "Drives: fields of a device that does not run ('%s')", str(g, 40).c_str());
        auto s = rows("drv=3FDC2");
        CHECK(s.size() == 4 && str(s[0], 4) == "FDC2 #3 [FDC2]" && !(s[1][1] & form::F_LIVE) && str(s[3], 4) == "Write protect yes", "drv=3FDC2 rows");
        { auto w = field("drv=3FDC2", 2); CHECK(str(w, 165) == "Applies after a restart" && str(w, 136) == "All drives are protected", "drv=3FDC2: the protect row says when"); }
        auto r = set("drv=1fdc", form::ACT_SET, "fdc", "image_disk1", "sd:/games/b.dsk");
        CHECK(r.size() && r[0] == 0 && str(r, 2) == "Set: save+restart on Exit" && has("[fdc]\r\nimage_disk1=sd:/games/b.dsk\r\n") && f0->mounts == fdcdev.mounts, "Drives: a device that does not run is only saved ('%s')", str(r, 2).c_str());
        r = set("drv=2FDC2", form::ACT_SET, "FDC2", "image_disk2", "sd:/games/a.dsk");
        CHECK(r.size() && r[0] == 0 && r[1] == 0 && str(r, 2) == "Set: save+restart on Exit" && has("image_disk2=sd:/games/a.dsk\r\n"), "Drives: the second controller's drive ('%s')", str(r, 2).c_str());
        r = set("drv=1FDC2", form::ACT_SET, "FDC2", "image_disk1", "sd:/cpm");
        CHECK(r.size() && r[0] == 1 && str(r, 2) == "Already in FDC2 #3", "Drives: the ini's values clash too ('%s')", str(r, 2).c_str());
        r = set("drv=1FDC2", form::ACT_SET, "FDC2", "image_disk1", "sd:/games/b.dsk");
        CHECK(r.size() && r[0] == 1 && str(r, 2) == "Already in Floppy 1", "Drives: across controllers ('%s')", str(r, 2).c_str());
        fdc = f0; }
      // a value too long for the editor is left alone
      { writefile(root + "/mzpico.ini", "[fdc]\r\nimage_disk1=sd:/" + std::string(70, 'v') + "\r\n[qd]\r\n");
        fdcdev = FDCDevice();
        auto e = field("drv=1fdc", 0);
        CHECK(e.size() && (e[1] & form::F_LOCK) && str(e, 72) == "Too long: edit it on a PC", "drv=1fdc: a long value is locked");
        auto r = set("drv=1fdc", form::ACT_SET, "fdc", "image_disk1", "sd:/games/a.dsk");
        CHECK(r.size() && r[0] == 1 && has(std::string(70, 'v').c_str()) && fdcdev.mounts == 0, "Drives: and not replaced"); }
      // the long path of a mounted image keeps its end on the help line
      { writefile(root + "/mzpico.ini", "[fdc]\r\n[qd]\r\n");
        system(("mkdir -p " + root + "/a_long_directory_name/another_one").c_str());
        writefile(root + "/a_long_directory_name/another_one/disk.dsk", "dsk");
        auto r = set("drv=1fdc", form::ACT_SET, "fdc", "image_disk1", "sd:/a_long_directory_name/another_one/disk.dsk");
        auto f = field("Drives", 0);
        CHECK(r.size() && r[0] == 0 && str(f, 136) == "= ..ame/another_one/disk.dsk", "Drives: a long path ('%s')", str(f, 136).c_str()); }
      fdcdev = FDCDevice(); qddev = QDDevice();
      writefile(root + "/mzpico.ini", "[menu]\r\nkey_b=x\r\n");
    }

    // --- 12i. INICHECK (0xB3): the ini the next boot loads, test-parsed
    {
      g_chk_env.deluxe = true; g_chk_env.heap_total = 176144; g_chk_env.heap_fixed = 16392;
      const uint16_t sizes[INIDEV_COUNT] = { 308, 848, 392, 316, 324, 4512, 412, 6800 };   // deluxe 2M W
      memcpy(g_chk_env.obj_size, sizes, sizeof(sizes));
      g_chk_env.file_source_size = 664;
      auto check = [&]() {
          std::vector<IniCheckRecord> v;
          cmd(uc::cmdX_INICHECK);
          for (;;) {
              cmd(uc::cmdSTSR); uint8_t s[4]; st4(s);
              if (s[0] & 0x80) { CHECK(false, "INICHECK error %d/%d", s[2], s[3]); break; }
              if (!(s[0] & 0x04)) break;
              CHECK(s[1] == uc::cmdX_INICHECK && s[2] == 96, "INICHECK record status %02x %d", s[1], s[2]);
              IniCheckRecord r; for (size_t i = 0; i < sizeof(r); i++) reinterpret_cast<uint8_t*>(&r)[i] = rd();
              v.push_back(r);
              if (v.size() > 40) { CHECK(false, "INICHECK stream does not end"); break; }
          }
          return v;
      };
      auto show = [](const std::vector<IniCheckRecord>& v) { if (getenv("INICHECK_SHOW")) for (auto& r : v) printf("    %d %d [%s] %s: %s / %s\n", r.severity, r.code, r.section, r.key, r.line1, r.line2); };
      const std::string sd_ini = root + "/mzpico.ini", fl_ini = fl + "/mzpico.ini";
      cmd(uc::cmdCLOSE);
      // the default ini, with the image its pico_rd names: nothing to say
      writefile(sd_ini, mzpico_default_ini); writefile(fl + "/pico_rd.img", std::string(65536, '\0'));
      unlink(fl_ini.c_str());
      { auto v = check(); CHECK(v.empty(), "INICHECK default ini is clean (%zu)", v.size()); show(v);
        uint8_t s[4]; cmd(uc::cmdSTSR); st4(s); CHECK(s[0] == 0x00 && s[1] == uc::cmdX_INICHECK && s[2] == 0 && s[3] == 0, "INICHECK empty list status %02x %02x %02x %02x", s[0], s[1], s[2], s[3]); }
      // it reads the file, not the configuration loaded at boot
      picoConfigPath = "flash:/mzpico.ini";
      writefile(sd_ini, "[sramdisk]\r\n[fdc]\r\n");
      { auto v = check(); CHECK(v.size() == 1 && v[0].severity == INICHK_ERROR && v[0].code == INICHK_NO_MGR && !strcmp(v[0].section, "pico_mgr") &&
                                !strcmp(v[0].line1, "No [pico_mgr] device") && !strcmp(v[0].line2, "no menu and no Setup"), "INICHECK no pico_mgr (%zu)", v.size()); show(v); }
      picoConfigPath = "sd:/mzpico.ini";
      // a port list of the wrong length halts boot; errors come first
      writefile(sd_ini, "[sramdisk]\r\n[pico_mgr]\r\n[floppy]\r\n[qd]\r\nimage=sd:/games/none.mzq\r\n[fdc]\r\nread_ports=0xD8\r\n");
      { auto v = check(); CHECK(v.size() == 3 && v[0].code == INICHK_PORT_COUNT && v[0].severity == INICHK_ERROR && !strcmp(v[0].section, "fdc") && !strcmp(v[0].key, "read_ports") &&
                                !strcmp(v[0].line1, "Needs 4 ports, has 1") && v[1].code == INICHK_UNKNOWN_TYPE && !strcmp(v[1].section, "floppy") &&
                                v[2].code == INICHK_PATH && !strcmp(v[2].section, "qd") && !strcmp(v[2].line1, "Image not found"), "INICHECK port count, unknown type, missing image (%zu)", v.size()); show(v); }
      // the card's files, through FatFS: an image that exists, a folder that does not
      writefile(sd_ini, "[sramdisk]\r\n[pico_mgr]\r\n[qd]\r\nimage=sd:/games/a.dsk\r\n[fdc]\r\nimage_disk1=sd:/games\r\nimage_disk2=sd:/nodir/x.dsk\r\nimage_disk3=sd:/games/new.dsk\r\n");
      { auto v = check(); CHECK(v.size() == 1 && v[0].code == INICHK_PATH && !strcmp(v[0].key, "image_disk2") && !strcmp(v[0].line1, "Folder not found"), "INICHECK paths (%zu)", v.size()); show(v); }
      // more than two devices on a port, and RAM that does not fit
      writefile(sd_ini, "[sramdisk]\r\n[pico_mgr]\r\n[qd]\r\n[qd2]\r\n[qd3]\r\n[pico_rd]\r\nsize=512K\r\n");
      { auto v = check(); bool full = false, ram = false; for (auto& r : v) { full |= r.code == INICHK_PORT_FULL && !strcmp(r.section, "qd3"); ram |= r.code == INICHK_RAM && !strcmp(r.section, "pico_rd"); }
        CHECK(full && ram, "INICHECK third listener and RAM (%zu)", v.size()); if (!(full && ram)) show(v); }
      // the RAM disks page and the check: one figure (the measured heap; the
      // model above, without one, has 170 KB for this disk)
      for (uint32_t kb : { 150, 70, 30 }) {
          rdpage::rd_sim_ram_free = kb * 1024;
          writefile(sd_ini, "[sramdisk]\r\n[pico_mgr]\r\n[pico_rd]\r\nsize=64K\r\n");
          cmd(uc::cmdX_FORM); wr(1); wr(0); wstr("RAMdisk"); wstr(""); wstr(""); wstr("");
          std::string fits;
          for (int guard = 0; guard < 40; guard++) {
              cmd(uc::cmdSTSR); if (!(st() & 0x04)) break;
              char t[34] = ""; for (int i = 0; i < 33; i++) t[i] = (char)rd();
              if (!strncmp(t + 4, "  Fits?", 7)) fits = t + 4;
          }
          auto v = check();
          const char* want = kb == 150 ? "  Fits?     yes" : kb == 70 ? "  Fits?     maybe not" : "  Fits?     no: RAM is short";
          CHECK(fits == want && (kb == 150 ? v.empty() : v.size() == 1 && v[0].code == INICHK_RAM && !strcmp(v[0].line2, kb == 70 ? "it may be skipped (no RAM)" : "it will be skipped (no RAM)")),
                "INICHECK and the RAM disks page agree at %u KB ('%s', %zu)", (unsigned)kb, fits.c_str(), v.size()); show(v);
      }
      rdpage::rd_sim_ram_free = 0;
      // a line iniparser refuses: boot falls back to flash:/, or halts
      writefile(sd_ini, "[sramdisk]\r\n[pico_mgr]\r\nnot a key\r\n");
      { auto v = check(); CHECK(v.size() == 1 && v[0].code == INICHK_SYNTAX && v[0].severity == INICHK_ERROR && !strcmp(v[0].key, "sd:/mzpico.ini") &&
                                !strcmp(v[0].line1, "Line 3 is not key=value") && !strcmp(v[0].line2, "the card will not start"), "INICHECK syntax, no flash ini (%zu)", v.size()); show(v); }
      writefile(fl_ini, "[sramdisk]\r\n[pico_mgr]\r\n[psg]\r\nvolume=200\r\n");
      { auto v = check(); CHECK(v.size() == 2 && v[0].code == INICHK_SYNTAX && !strcmp(v[0].line2, "flash:/mzpico.ini is used") &&
                                v[1].code == INICHK_VALUE && !strcmp(v[1].section, "psg"), "INICHECK syntax: the flash ini is checked instead (%zu)", v.size()); show(v); }
      writefile(fl_ini, "[sramdisk\r\n");
      { auto v = check(); CHECK(v.size() == 2 && v[0].code == INICHK_SYNTAX && v[1].code == INICHK_SYNTAX && !strcmp(v[1].key, "flash:/mzpico.ini") &&
                                !strcmp(v[0].line2, "the card will not start"), "INICHECK both files refused (%zu)", v.size()); show(v); }
      // no sd:/ ini: flash:/ is the one; none at all halts
      unlink(sd_ini.c_str()); writefile(fl_ini, "[pico_mgr]\r\n");
      { auto v = check(); CHECK(v.size() == 1 && v[0].code == INICHK_NO_BOOT, "INICHECK reads flash:/ when sd:/ has none (%zu)", v.size()); show(v); }
      unlink(fl_ini.c_str());
      { auto v = check(); CHECK(v.size() == 1 && v[0].code == INICHK_NO_INI && v[0].severity == INICHK_ERROR, "INICHECK no ini at all (%zu)", v.size()); show(v); }
      writefile(sd_ini, "[sramdisk]\r\n[pico_mgr]\r\n;" + std::string(17000, 'x') + "\r\n");
      { auto v = check(); CHECK(v.size() == 1 && v[0].code == INICHK_MORE && !strcmp(v[0].line1, "File above 16 KB"), "INICHECK file too big (%zu)", v.size()); show(v); }
      // an open file owns the FIL: busy; a new command ends a half-read list
      writefile(sd_ini, "[fdc]\r\n");
      cmd(uc::cmdOPEN); wr(FA_READ); wstr("sd:/hello.txt");
      cmd(uc::cmdX_INICHECK); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errBUSY, "INICHECK with a file open is busy"); }
      cmd(uc::cmdCLOSE);
      cmd(uc::cmdX_INICHECK); { uint8_t s[4]; st4(s); CHECK(s[0] == 0x04 && s[2] == 96, "INICHECK first record waits (%02x %d)", s[0], s[2]); }
      for (int i = 0; i < 10; i++) rd();
      cmd(uc::cmdX_INI); wr(0); wstr(""); { uint8_t s[4]; st4(s); CHECK(s[0] == 0x04 && s[2] == 112, "INI replaces a half-read INICHECK list"); }
      { auto v = check(); CHECK(v.size() == 2 && v[0].code == INICHK_NO_MGR && v[1].code == INICHK_NO_BOOT, "INICHECK again after that (%zu)", v.size()); show(v); }
      cmd(uc::cmdRESET);
      unlink(sd_ini.c_str()); unlink((fl + "/pico_rd.img").c_str());
    }

    // --- 13. RESET closes everything and returns to the root
    cmd(uc::cmdCHDIR); wstr("games"); cmd(uc::cmdOPEN); wr(FA_READ); wstr("a.dsk"); cmd(uc::cmdRESET);
    st_is(0x00, 0x00, 0x00, 0x00, "RESET status"); cmd(uc::cmdGETCWD); CHECK(rstr() == "sd:/", "RESET returns to root");

    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
