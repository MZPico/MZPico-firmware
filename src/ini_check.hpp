#pragma once
// Test-parse of mzpico.ini (unicard INICHECK 0xB3, Settings "Restart the
// card"): what the NEXT boot would do with the file, reported as records
// the Z80 can show - without creating a device or touching a running one.
//
// ini_check.cpp is pure C++ (no Pico SDK, no FatFS, no iniparser: the real
// iniparser_load keeps ~6 KB of line buffers on the stack, far beyond the
// ~2 KB of core 1 inside a bus handler). It follows device.cpp's
// device_main1 and the devices' readConfig step by step; the rules they
// share live here (ini_parse_ports, ini_parse_size) and boot calls them.
// tests/ini_check runs it on the host.
#include <stdint.h>
#include <stddef.h>

enum : uint8_t { INICHK_WARNING = 1, INICHK_ERROR = 2 };

// What a record is about. Errors: boot halts, or the menu (and so
// Settings) is lost. Warnings: something is skipped or ignored.
enum IniCheckCode : uint8_t {
    INICHK_SYNTAX       = 1,   // E a line iniparser rejects: the whole file is refused
    INICHK_NO_INI       = 2,   // E no usable mzpico.ini on sd:/ or flash:/: boot halts
    INICHK_PORT_COUNT   = 3,   // E read_ports/write_ports with the wrong count: boot halts
    INICHK_NO_MGR       = 4,   // E no running [pico_mgr]: no menu, no Settings
    INICHK_NO_IMAGE     = 5,   // E [sramdisk] image= empty: no byte source behind its ports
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
constexpr uint32_t INI_CHECK_MAX_FILE = 16384;   // as rewrite_ini / INI (unicard.cpp)

// Device types in the order of the checker's own table
enum IniDevType : uint8_t {
    INIDEV_SRAMDISK, INIDEV_FDC, INIDEV_QD, INIDEV_RAMDISK, INIDEV_PICO_RD,
    INIDEV_PICO_MGR, INIDEV_PSG, INIDEV_CTC, INIDEV_COUNT
};

// The checker's port table for a type, for static_asserts against the
// device headers (ini_check_env.cpp)
struct IniDevPorts {
    const char* name;
    uint8_t nread, nwrite;
    uint8_t rd[16], wr[16];        // the default ports
    uint8_t base_rule;             // 0 base+i, 1 ramdisk (read 0 stays 0xF8), 2 fixed
    uint8_t deluxe_only;
    uint8_t rd_side_effect;        // bit i: read port i returns no data (a reset strobe)
};
const IniDevPorts& ini_dev_ports(IniDevType t);

enum { INI_STAT_NO_VOLUME = -2, INI_STAT_NO_DIR = -1, INI_STAT_MISSING = 0, INI_STAT_FILE = 1, INI_STAT_DIR = 2 };

// What the checker needs to know about the build and the card
struct IniCheckEnv {
    bool deluxe = false;
    bool wifi = false;
    // RAM model (0 = unknown: the RAM check is skipped)
    uint32_t heap_total = 0;            // the whole heap, linker symbols
    uint32_t heap_fixed = 0;            // taken before the first device (snoop rings)
    uint16_t obj_size[INIDEV_COUNT] = {};   // sizeof the device classes
    uint16_t file_source_size = 0;      // sizeof(FileSource), without its cache
    uint32_t menu_size = 0, explorer_size = 0;   // sramdisk in_ram=true copies
    // INI_STAT_* for an sd:/ or flash:/ path; *size for a file
    int (*stat)(void* ctx, const char* path, uint32_t* size) = nullptr;
    void* ctx = nullptr;
};

// Comma-separated port list ("0xD8, 0xD9" or decimal), exactly as boot
// reads read_ports/write_ports: entries above 0xFF are dropped, an entry
// that is no number counts as 0. Stores at most max ports, returns how
// many the list holds (may exceed max). *bad: entries that are not wholly
// a number; *over: entries dropped for being above 0xFF.
int ini_parse_ports(const char* s, uint8_t* out, int max, int* bad = nullptr, int* over = nullptr);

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
int ini_check_run(void* fil, void* fno, IniCheckRecord* out, int max);

// ---- ini_check_env.cpp (firmware) / the test ----
void ini_check_env(IniCheckEnv& env);
