#pragma once
// Test-parse of mzpico.ini (unicard INICHECK 0xB3, Settings "Restart the
// card"): what the NEXT boot would do with the file, reported as records
// the Z80 can show - without creating a device or touching a running one.
//
// ini_check.cpp is pure C++ (no Pico SDK, no FatFS, no iniparser: the real
// iniparser_load keeps ~6 KB of line buffers on the stack, core 1 has 4 KB:
// docs/design/core-stacks.md). It follows device.cpp's
// device_main1 and the devices' readConfig step by step; the rules they
// share (dev_ports.hpp: the port table, dev_parse_ports; ini_parse_size
// here) are called by boot too.
// tests/ini_check runs it on the host.
#include <stdint.h>
#include <stddef.h>
#include "dev_ports.hpp"   // IniDevType, the port table and rules (shared with boot and the Settings pages)

enum : uint8_t { INICHK_WARNING = 1, INICHK_ERROR = 2 };

// What a record is about. Errors: boot halts, or the menu (and so
// Settings) is lost. Warnings: something is skipped or ignored.
enum IniCheckCode : uint8_t {
    INICHK_SYNTAX       = 1,   // E a line iniparser rejects: the whole file is refused
    INICHK_NO_INI       = 2,   // E no usable mzpico.ini on sd:/ or flash:/: boot halts
    INICHK_PORT_COUNT   = 3,   // E read_ports/write_ports with the wrong count: boot halts
    INICHK_NO_MGR       = 4,   // E no running [pico_mgr]: no menu, no Settings
    INICHK_NO_IMAGE     = 5,   // W [sramdisk] image= empty: @menu is used
    INICHK_UNKNOWN_TYPE = 10,  // W section of no known type: skipped
    INICHK_BOARD        = 11,  // W device type this board cannot run: skipped
    INICHK_PORT_VALUE   = 12,  // W a port number that is not what it looks like
    INICHK_PORT_FULL    = 13,  // W (E for pico_mgr) third device on a port: not wired there
    INICHK_PORT_SHARED  = 14,  // W (E for pico_mgr) two devices on one port
    INICHK_RAM          = 15,  // W the device's buffers (may) not fit: skipped
    INICHK_PATH         = 16,  // W an image that cannot be used
    INICHK_VALUE        = 17,  // W a value the firmware does not understand: default used
    INICHK_UNKNOWN_KEY  = 18,  // W a key the firmware does not read
    INICHK_NO_BOOT      = 19,  // W no [sramdisk] answers the ROM's boot probe: no menu at start
    INICHK_COW          = 20,  // W mode=cow that cannot start: device skipped
    INICHK_MORE         = 21,  // W the list is cut: more problems than records
};

// One problem, as streamed to the Z80 (96 bytes, strings NUL-padded and
// always NUL-terminated). The two text lines fit the Settings page (28
// columns); section and key say where to look (either may be empty).
struct IniCheckRecord {
    uint8_t severity;      // INICHK_WARNING / INICHK_ERROR
    uint8_t code;          // IniCheckCode
    char section[16];
    char key[20];
    char line1[29];
    char line2[29];
};
static_assert(sizeof(IniCheckRecord) == 96, "the Z80 reads 96-byte records");

constexpr int INI_CHECK_MAX_RECORDS = 16;
constexpr uint32_t INI_CHECK_MAX_FILE = 16384;   // as ini_edit::MAX_FILE

enum { INI_STAT_NO_VOLUME = -2, INI_STAT_NO_DIR = -1, INI_STAT_MISSING = 0, INI_STAT_FILE = 1, INI_STAT_DIR = 2 };

// The Settings pages' verdict on something that takes a big piece of RAM -
// a RAM disk that is switched on ("Fits?"), the SRAM card's copy ("Copy
// into RAM") - from the heap measured on the running card
// (rdpage::ram_verdicts, setup_page_ramdisks.cpp)
constexpr int INI_RAM_JUDGED = 3;       // [pico_rd], [ramdisk], [sramdisk]
enum : uint8_t { INI_RAM_ALONE = 0, INI_RAM_WITH_DISK = 1, INI_RAM_WITH_COPY = 2 };
struct IniDiskRam {
    char sec[32];
    uint8_t fit;                        // rdpage::Fit: 0 yes, 1 maybe, 2 no
    uint8_t with;                       // "no" only beside: a RAM disk / the SRAM card's copy (ALONE: not at all)
    uint32_t need, has;                 // bytes; has: with the others' needs taken off
    uint32_t all;                       // the heap for all of them
};

// What the checker needs to know about the build and the card
struct IniCheckEnv {
    bool deluxe = false;
    bool wifi = false;
    // RAM model, for what the RAM disks page does not judge (0 = unknown: the RAM check is skipped)
    uint32_t heap_total = 0;            // the whole heap, linker symbols
    uint32_t heap_fixed = 0;            // taken before the first device (snoop rings)
    uint16_t obj_size[INIDEV_COUNT] = {};   // sizeof the device classes
    uint16_t file_source_size = 0;      // sizeof(FileSource), without its cache
    // What the RAM disks and SRAM card pages judge, with their verdicts: they
    // go before the model, so that the pages and the check say the same
    IniDiskRam disk[INI_RAM_JUDGED] = {};
    uint8_t ndisk = 0;
    uint32_t menu_size = 0, explorer_size = 0;   // sramdisk in_ram=true copies
    // INI_STAT_* for an sd:/ or flash:/ path; *size for a file
    int (*stat)(void* ctx, const char* path, uint32_t* size) = nullptr;
    void* ctx = nullptr;
};

// A size: bytes, K/M suffix, hex with 0x (ramdisk/pico_rd size=). *junk:
// set when the text is not wholly a size.
uint32_t ini_parse_size(const char* s, bool* junk = nullptr);

constexpr int INI_CHECK_NO_MEMORY = -1;
constexpr int INI_CHECK_SYNTAX = -2;

// Checks one ini text. text[len] must be writable; the text is modified
// (parsed in place). Returns the number of records written to out (errors
// first, 0 = the configuration is fine), INI_CHECK_NO_MEMORY, or
// INI_CHECK_SYNTAX with *bad_line = the first line iniparser refuses
// (boot does not use such a file at all) and *too_long set when the
// reason is its length.
int ini_check(char* text, size_t len, const IniCheckEnv& env,
              IniCheckRecord* out, int max, int* bad_line, bool* too_long);

// ---- ini_check_run.cpp (FatFS) ----
// The file the next boot loads - sd:/mzpico.ini if it is there and parses,
// else flash:/mzpico.ini, as device_main1 - checked into out. Returns the
// record count or INI_CHECK_NO_MEMORY. fil and fno are scratch (a FIL and
// a FILINFO, passed as void* to keep ff.h out of this header).
// held: heap the caller took for this check (the record list) - not taken
// when the RAM disks page measures, so it is given back to the figure.
// draft: unless nullptr, the text the file draft_path is about to get
// (Settings' unsaved changes) - checked in the place of that file.
// gone: a file that will not be there any more then.
int ini_check_run(void* fil, void* fno, IniCheckRecord* out, int max, uint32_t held,
                  const char* draft_path = nullptr, const char* draft = nullptr, const char* gone = nullptr);

// ---- ini_check_env.cpp (firmware) / the test ----
void ini_check_env(IniCheckEnv& env);
