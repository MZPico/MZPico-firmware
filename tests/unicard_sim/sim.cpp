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
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <fstream>
#include <algorithm>
#include <sys/stat.h>

namespace rdpage { extern uint32_t rd_sim_ram_free; }   // setup_page_ramdisks_env.cpp: the heap the RAM disks page sees
namespace srpage { extern uint32_t sr_sim_ram_held; }   // setup_page_sram_env.cpp: the RAM copy the running SRAM card holds

FDCDevice* fdc = nullptr; QDDevice* qd = nullptr;
DEV_ENTRY devices[MAX_DEVICES]; uint8_t device_count = 0;
std::vector<std::pair<std::string, SectionConfig>> picoConfig;
std::string picoConfigPath;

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
    cmd(uc::cmdCLOSE); st_is(0x00, 0x54, 0x00, 0x00, "CLOSE @basic");
    // SERVEDSUM: 16-bit sum of everything served since OPEN (loader verification)
    cmd(uc::cmdOPEN); wr(FA_READ); wstr("@menu");
    { uint16_t sum = 0; for (size_t i = 0; i < sizeof(mzf_menu); i++) sum += rd();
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
    // --- 12f. RESTART flushes and reboots (stubbed); INIDEFAULT takes a volume
    cmd(uc::cmdX_RESTART); CHECK(g_restarts == 0, "RESTART waits for its status read");
    st_is(0x00, uc::cmdX_RESTART, 0x00, 0x00, "RESTART answered"); CHECK(g_restarts == 1, "RESTART starts after the 4th status byte");
    cmd(uc::cmdX_RESTART); cmd(uc::cmdSTSR); st(); st(); cmd(uc::cmdX_INFO); CHECK(g_restarts == 1, "another command cancels an unread RESTART");
    cmd(uc::cmdX_INIDEFAULT); wstr("sd:"); st_is(0x00, uc::cmdX_INIDEFAULT, 0x00, 0x00, "INIDEFAULT sd:");
    cmd(uc::cmdX_INIDEFAULT); wstr("cloud:"); { uint8_t s[4]; st4(s); CHECK((s[0] & 0x80) && s[2] == uc::errFATFS, "INIDEFAULT refuses other volumes"); }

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
      writefile(root + "/mzpico.ini", "; c\r\n[sramdisk]\r\nimage=@menu\r\n[ fdc ]\r\nimage_disk1 = sd:/a.dsk ; note\r\nenabled=false\r\n[cloud]\r\nwifi_password=\"a;b\\\"c\"\r\n[fdc]\r\nimage_disk1=sd:/b.dsk\r\n[foo2]\r\nx=1");
      auto secs = ini_stream(2, "");
      std::string sl; for (auto& r : secs) sl += str(r, 0, 32) + "/" + str(r, 32, 12) + "/" + std::to_string(r[44]) + " ";
      CHECK(sl == "sramdisk/sramdisk/3 fdc/fdc/7 cloud/cloud/1 foo2/foo/0 ", "INI sections: '%s'", sl.c_str());
      auto fdcv = ini_stream(3, "FDC");
      CHECK(fdcv.size() == 2 && str(fdcv[0], 0, 32) == "image_disk1" && str(fdcv[0], 32, 80) == "sd:/b.dsk" && str(fdcv[1], 32, 80) == "false", "INI fdc keys: last definition, comment cut");
      auto cl = ini_stream(3, "cloud");
      CHECK(cl.size() == 1 && str(cl[0], 32, 80) == "a;b\"c", "INI quoted value: '%s'", cl.empty() ? "" : str(cl[0], 32, 80).c_str());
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
        return recs;
      };
      auto out = [&](int n) { std::vector<uint8_t> r(n); uint8_t s[4]; st4(s); if (s[0] & 0x80) { r.clear(); return r; } for (int i = 0; i < n; i++) r[i] = rd(); return r; };
      auto str = [](const std::vector<uint8_t>& r, int off) { return std::string((const char*)r.data() + off); };
      auto slurp = [&]() { std::ifstream f(root + "/mzpico.ini", std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
      auto pg = rows("", 10);
      { std::string l; for (auto& r : pg) l += str(r, 1) + "/" + std::to_string(r[0]) + " "; CHECK(l == "Card/0 RAMdisks/6 Clock/5 Config/3 Devices/6 Options/4 ", "FORM pages (frugal, no W): '%s'", l.c_str()); }
      writefile(root + "/mzpico.ini", "; c\r\n[sramdisk]\r\nimage=@menu\r\n[fdc]\r\nimage_disk1 = sd:/a.dsk ; note\r\nFS_DISK1=cpm\r\nmy_key=7\r\n[qd]\r\nenabled=false\r\n[pico_mgr]\r\n[foo2]\r\nx=1\r\n");
      auto il = rows("ini");
      CHECK(il.size() == 7 && il[0][0] == form::VERSION && (il[0][1] & form::PF_LIST) && il[0][2] == 6 && str(il[0], 4) == "Sections of mzpico.ini:", "FORM ini: header, 5 sections + add (%zu)", il.size());
      CHECK(il.size() == 7 && str(il[1], 4) == "sramdisk  SRAM card (boot)" && (il[1][1] & form::F_PROT) && str(il[3], 4) == "qd        (switched off)" && str(il[5], 4) == "foo2      (unknown type)" && il[6][0] == form::W_ADD, "FORM ini rows");
      auto i0 = rows("ini0");
      CHECK(i0.size() == 6 && str(i0[3], 4) == "qd        (off)" && str(i0[1], 4) == "sramdisk  ", "FORM ini0: the unentered list");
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
      form(3, form::ACT_NEXT, "=fdc", "fdc", "fs_disk1"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 4 && str(r, 2) == "Saved: restart on Config" && slurp().find("FS_DISK1") == std::string::npos, "FORM set: choice to auto deletes the key"); }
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
      CHECK(dv.size() == 1 + 8 && (dv[0][1] & form::PF_LIST) && str(dv[0], 4) == "Device             On  Port", "FORM Devices: 5 sections + 3 absent types (%zu)", dv.size());
      CHECK(dv.size() == 9 && str(dv[1], 4) == "SRAM card (boot)   on  0xF8" && str(dv[2], 4) == "Menu and explorer  on  0x50" && str(dv[3], 4) == "Floppy drives      on  0xD8"
            && str(dv[4], 4) == "Quick Disk         off 0xF4" && (dv[4][1] & form::F_DIM) && str(dv[5], 4) == "SN76489 sound      (Deluxe)" && (dv[5][1] & form::F_LOCK)
            && str(dv[6], 4) == "Paged RAM disk     (Deluxe)" && str(dv[7], 4) == "MZPico RAM disk    off 0x45" && str(dv[8], 4) == "8253 beeper        (Deluxe)", "FORM Devices rows");
      form(2, 2, "Devices"); { auto f = out(194); CHECK(f.size() && f[0] == form::W_LINK && str(f, 40) == "dev=fdc" && str(f, 8) == "fdc" && str(f, 136) == "fdc: ports D8-DF", "FORM field: a device row"); }
      form(2, 4, "Devices"); { auto f = out(194); CHECK(f.size() && (f[1] & form::F_LOCK) && str(f, 72) == "Needs the Deluxe board", "FORM field: a device of another board"); }
      auto d1 = rows("dev=fdc");
      CHECK(d1.size() == 4 && str(d1[0], 4) == "[fdc] Floppy drives" && str(d1[1], 4) == "Switched on        yes" && d1[1][0] == form::W_TOGGLE && str(d1[2], 4) == "Base port          0xD8" && d1[2][0] == form::W_PORT
            && str(d1[3], 4) == "All its settings..." && d1[3][0] == form::W_LINK, "FORM dev=fdc rows (%zu)", d1.size());
      form(2, 2, "dev=fdc"); { auto f = out(194); CHECK(f.size() && str(f, 40) == "=fdc", "FORM field: the link to the section's keys"); }
      form(1, 0, "dev=psg"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM dev= of another board's type"); }
      form(3, form::ACT_NEXT, "dev=fdc", "fdc", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 0 && str(r, 2) == "Saved: restart on Config" && slurp().find("[fdc]\r\nenabled=false\r\n") != std::string::npos, "FORM dev: switched off"); }
      { auto l = rows("Devices"); CHECK(l.size() == 9 && str(l[3], 4) == "Floppy drives      off 0xD8", "FORM Devices follows the file"); }
      form(3, form::ACT_NEXT, "dev=fdc", "fdc", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("[fdc]\r\n[qd]") != std::string::npos, "FORM dev: switched on, the key goes"); }
      form(3, form::ACT_NEXT, "dev=pico_mgr", "pico_mgr", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Needed for the menu" && slurp().find("[pico_mgr]\r\n[fdc]") != std::string::npos, "FORM dev: pico_mgr stays on"); }
      { const std::string before = slurp();
        form(3, form::ACT_SET, "dev=fdc", "fdc", "base_port", "0x4E"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Port 50 is used by pico_mgr" && slurp() == before, "FORM dev: a taken port is refused ('%s')", r.size() ? str(r, 2).c_str() : ""); }
        form(3, form::ACT_SET, "dev=qd", "qd", "base_port", "0xD8"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Saved, but fdc uses D8" && slurp().find("base_port=0xD8\r\n") != std::string::npos, "FORM dev: a device that is off moves with a warning"); }
        form(3, form::ACT_NEXT, "dev=qd", "qd", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Port D8 is used by fdc" && slurp().find("[qd]\r\nenabled=false\r\n") != std::string::npos, "FORM dev: and cannot be switched on there"); }
        form(3, form::ACT_DEFAULT, "dev=qd", "qd", "base_port"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 1 && slurp() == before, "FORM dev: DEL puts the port back (row %d)", r.size() ? r[1] : -1); } }
      form(3, form::ACT_SET, "dev=fdc", "fdc", "base_port", "0xb8"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 1 && slurp().find("[fdc]\r\nbase_port=0xB8\r\n") != std::string::npos, "FORM dev: a free port is written (row %d)", r.size() ? r[1] : -1); }
      { auto l = rows("Devices"); CHECK(l.size() == 9 && str(l[3], 4) == "Floppy drives      on  0xB8", "FORM Devices shows the new port"); }
      form(3, form::ACT_NEXT, "dev=pico_rd", "pico_rd", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("[pico_rd]\r\nenabled=true\r\n") != std::string::npos, "FORM dev: an absent device is added"); }
      { auto l = rows("Devices"); CHECK(l.size() == 9 && str(l[6], 4) == "MZPico RAM disk    on  0x45" && str(l[7], 4) == "Paged RAM disk     (Deluxe)", "FORM Devices: the added device is a section now"); }
      // the Options editor writes the same change and says what is wrong with it
      form(3, form::ACT_SET, "=pico_rd", "pico_rd", "base_port", "0x4F"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && str(r, 2) == "Saved, but pico_mgr uses 50" && slurp().find("base_port=0x4F\r\n") != std::string::npos, "FORM =section: a clash is a warning ('%s')", r.size() ? str(r, 2).c_str() : ""); }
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
      auto pg = rows("RAMdisks");
      CHECK(pg.size() == 8 && pg[0] == "RAM disks (after a restart)" && pg[1] == "MZPico RAM disk    on" && pg[2] == "  Size      64K" && pg[3] == "  Storage   a file"
            && pg[4] == "  Image     flash:/pico_rd.i" && pg[5] == "  Read only no" && pg[6] == "  Fits?     yes" && pg[7] == "Paged RAM disk     (Deluxe)", "FORM RAMdisks rows (%zu)", pg.size());
      form(2, 5, "RAMdisks"); { auto f = out(194); CHECK(f.size() && f[0] == form::W_INFO && str(f, 8) == "pico_rd" && str(f, 136) == "RAM: needs 1K, has 150K" && str(f, 165) == "flash:/ the image is there", "FORM field: the fit row ('%s')", f.size() ? str(f, 136).c_str() : ""); }
      form(2, 3, "RAMdisks"); { auto f = out(194); CHECK(f.size() && f[0] == form::W_FILE && f[3] == 0 && str(f, 40) == "image" && str(f, 72) == "flash:/pico_rd.img", "FORM field: the image row, any file"); }
      // the picker's answer: an image that is there brings its size - two keys in one SET
      form(3, form::ACT_SET, "RAMdisks", "pico_rd", "image", "flash:/POP800RD.IMG");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 3 && str(r, 2) == "Saved: size is the image's"
            && slurp() == "[sramdisk]\r\n[pico_rd]\r\nimage=flash:/POP800RD.IMG\r\nsize=512K\r\n[pico_mgr]\r\n", "FORM RAMdisks: image + size ('%s')", slurp().c_str()); }
      // a file -> image+RAM: mode=cow; the Advanced link appears
      form(3, form::ACT_NEXT, "RAMdisks", "pico_rd", "storage");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 2 && str(r, 2) == "Saved: restart on Config" && slurp().find("size=512K\r\nmode=cow\r\n[pico_mgr]") != std::string::npos, "FORM RAMdisks: to cow ('%s')", slurp().c_str()); }
      { auto l = rows("RAMdisks"); CHECK(l.size() == 9 && l[3] == "  Storage   image+RAM (cow)" && l[7] == "  Advanced...", "FORM RAMdisks: the cow rows (%zu)", l.size()); }
      form(2, 6, "RAMdisks"); { auto f = out(194); CHECK(f.size() && f[0] == form::W_LINK && str(f, 40) == "rdadv=pico_rd", "FORM field: the Advanced link"); }
      { auto a = rows("rdadv=pico_rd"); CHECK(a.size() == 7 && a[0] == "[pico_rd] image+RAM (cow)" && a[1] == "Pool, KB       72" && a[5] == "Fits in RAM?   yes", "FORM rdadv rows (%zu)", a.size()); }
      form(3, form::ACT_SET, "rdadv=pico_rd", "pico_rd", "cow_pool", "100"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 0 && slurp().find("cow_pool=100\r\n") != std::string::npos, "FORM rdadv: the pool"); }
      form(3, form::ACT_SET, "rdadv=pico_rd", "pico_rd", "cow_pool", "250"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Needs 255K of RAM, has 150K" && slurp().find("cow_pool=100\r\n") != std::string::npos, "FORM rdadv: a pool the RAM cannot hold ('%s')", r.size() ? str(r, 2).c_str() : ""); }
      form(3, form::ACT_NEXT, "rdadv=pico_rd", "pico_rd", "learn"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 1 && slurp().find("learn=true\r\n") != std::string::npos, "FORM rdadv: learn"); }
      // image+RAM -> RAM: image, mode and the size only flash could hold - three keys
      form(3, form::ACT_NEXT, "RAMdisks", "pico_rd", "storage");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 2 && str(r, 2) == "Saved: 64K is what RAM holds"
            && slurp() == "[sramdisk]\r\n[pico_rd]\r\nsize=64K\r\ncow_pool=100\r\nlearn=true\r\n[pico_mgr]\r\n", "FORM RAMdisks: to RAM ('%s')", slurp().c_str()); }
      // RAM -> a file: the default image, which is there
      form(3, form::ACT_NEXT, "RAMdisks", "pico_rd", "storage"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("image=flash:/pico_rd.img\r\n") != std::string::npos, "FORM RAMdisks: to a file"); }
      // sizes: 1M is 960K more than the 64K file, the stub's volume has 2000K
      form(3, form::ACT_SET, "RAMdisks", "pico_rd", "size", "1M"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("size=1M\r\n") != std::string::npos, "FORM RAMdisks: 1M"); }
      form(2, 5, "RAMdisks"); { auto f = out(194); CHECK(f.size() && str(f, 165) == "flash:/ needs 960K, has 1.9M", "FORM field: the volume line ('%s')", f.size() ? str(f, 165).c_str() : ""); }
      form(3, form::ACT_NEXT, "RAMdisks", "pico_rd", "size"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 1 && slurp().find("size=64K\r\n") != std::string::npos, "FORM RAMdisks: the round of sizes"); }
      // off and on; a disk that is not in the file comes with the default ini's keys
      form(3, form::ACT_NEXT, "RAMdisks", "pico_rd", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 0 && slurp().find("enabled=false\r\n") != std::string::npos, "FORM RAMdisks: off"); }
      form(3, form::ACT_NEXT, "RAMdisks", "pico_rd", "enabled"); { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp().find("enabled") == std::string::npos, "FORM RAMdisks: on, the key goes"); }
      writefile(root + "/mzpico.ini", "[sramdisk]\r\n[pico_mgr]\r\n");
      form(3, form::ACT_NEXT, "RAMdisks", "pico_rd", "enabled");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && slurp() == "[sramdisk]\r\n[pico_mgr]\r\n[pico_rd]\r\nenabled=true\r\nimage=flash:/pico_rd.img\r\n", "FORM RAMdisks: added ('%s')", slurp().c_str()); }
      // refusals write nothing
      { rdpage::rd_sim_ram_free = 40 * 1024;
        const std::string before = slurp();
        form(3, form::ACT_DEFAULT, "RAMdisks", "pico_rd", "storage"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && str(r, 2) == "Needs 64K of RAM, has 40K" && slurp() == before, "FORM RAMdisks: RAM that is not there ('%s')", r.size() ? str(r, 2).c_str() : ""); }
        form(3, form::ACT_SET, "RAMdisks", "pico_rd", "image", "cloud:/x.img"); { auto r = out(63); CHECK(r.size() && r[0] == 1 && slurp() == before, "FORM RAMdisks: no such volume ('%s')", r.size() ? str(r, 2).c_str() : ""); }
        form(3, form::ACT_NEXT, "RAMdisks", "ramdisk", "enabled"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM && slurp() == before, "FORM RAMdisks: no paged disk on Frugal"); }
        form(3, form::ACT_NEXT, "RAMdisks", "fdc", "enabled"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM RAMdisks: another device's section"); } }
      form(1, 0, "rdadv=fdc"); { uint8_t s4[4]; st4(s4); CHECK((s4[0] & 0x80) && s4[2] == uc::errBAD_PARAM, "FORM rdadv= of another device"); }
      rdpage::rd_sim_ram_free = 0;
      writefile(root + "/mzpico.ini", "[menu]\r\nkey_b=x\r\n");
      cmd(uc::cmdCLOSE);
    }

    // --- 12k. FORM: the SRAM card's rows on its Devices sub-page (setup_page_sram.hpp, issue #43).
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
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 4 && str(r, 2) == "Saved. Next: Read only = no" && slurp() == "[sramdisk]\r\nin_ram=true\r\n[pico_mgr]\r\n", "FORM sramdisk: in_ram ('%s')", slurp().c_str()); }
      form(3, form::ACT_NEXT, PG, "sramdisk", "read_only");
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 3 && str(r, 2) == "Saved: restart on Config" && slurp() == "[sramdisk]\r\nin_ram=true\r\nread_only=false\r\n[pico_mgr]\r\n", "FORM sramdisk: read_only ('%s')", slurp().c_str()); }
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
      { auto r = out(63); CHECK(r.size() && r[0] == 0 && r[1] == 2 && str(r, 2) == "Saved: restart on Config" && slurp() == "[sramdisk]\r\nin_ram=true\r\nread_only=false\r\n[pico_mgr]\r\n", "FORM sramdisk: CR switches it back on ('%s')", slurp().c_str()); }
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

    // --- 13. RESET closes everything and returns to the root
    cmd(uc::cmdCHDIR); wstr("games"); cmd(uc::cmdOPEN); wr(FA_READ); wstr("a.dsk"); cmd(uc::cmdRESET);
    st_is(0x00, 0x00, 0x00, 0x00, "RESET status"); cmd(uc::cmdGETCWD); CHECK(rstr() == "sd:/", "RESET returns to root");

    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
