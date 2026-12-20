#include "ini_catalog.hpp"
#include <string.h>

// Section types the setup program can show and add. [menu] entries are
// edited elsewhere (key_<c> = description|action), so it has no keys here.
static const IniSection SECTIONS[] = {
    { "sramdisk", 0, 1, "SRAM card (boot)" },
    { "fdc",      0, 1, "Floppy drives" },
    { "qd",       0, 1, "Quick Disk" },
    { "ramdisk",  1, 1, "Paged RAM disk" },   // Deluxe only (RamDisk::supportedOnBoard)
    { "pico_rd",  0, 1, "MZPico RAM disk" },
    { "pico_mgr", 0, 1, "Menu and explorer" },
    { "psg",      1, 1, "SN76489 sound" },
    { "ctc",      1, 1, "8253 beeper" },
    { "cloud",    2, 0, "WiFi, cloud:/" },
    { "clock",    0, 0, "Date and time" },   // clock.cpp, every board
    { "menu",     0, 0, "Boot menu entries" },
};

#define B(s, k, d, t)                 { s, k, INI_BOOL, 0, 1, d, "", t }
#define I(s, k, lo, hi, d, t)         { s, k, INI_INT, lo, hi, d, "", t }
#define C(s, k, d, ch, t)             { s, k, INI_CHOICE, 0, 0, d, ch, t }
#define S(s, k, d, t)                 { s, k, INI_STRING, 0, 0, d, "", t }
#define P(s, k, d, t)                 { s, k, INI_PATH, 0, 0, d, "", t }

static const IniKey KEYS[] = {
    // sramdisk.cpp
    P("sramdisk", "image", "@menu", "Boot image (MZF or @menu)"),
    B("sramdisk", "allow_boot", "true", "Boot from it at start"),
    B("sramdisk", "read_only", "true", "Write protected"),
    B("sramdisk", "in_ram", "false", "Copy the image into RAM"),
    I("sramdisk", "size", 0, 65535, "0", "Size in bytes (0 = image)"),
    // fdc.cpp
    P("fdc", "image_disk1", "", "Drive 1: DSK or directory"),
    P("fdc", "image_disk2", "", "Drive 2: DSK or directory"),
    P("fdc", "image_disk3", "", "Drive 3: DSK or directory"),
    P("fdc", "image_disk4", "", "Drive 4: DSK or directory"),
    C("fdc", "fs_disk1", "auto", "auto|basic|cpm", "Drive 1 directory format"),
    C("fdc", "fs_disk2", "auto", "auto|basic|cpm", "Drive 2 directory format"),
    C("fdc", "fs_disk3", "auto", "auto|basic|cpm", "Drive 3 directory format"),
    C("fdc", "fs_disk4", "auto", "auto|basic|cpm", "Drive 4 directory format"),
    B("fdc", "write_protected", "false", "All drives write protected"),
    B("fdc", "write_protected1", "", "Drive 1 write protected"),
    B("fdc", "write_protected2", "", "Drive 2 write protected"),
    B("fdc", "write_protected3", "", "Drive 3 write protected"),
    B("fdc", "write_protected4", "", "Drive 4 write protected"),
    // qd.cpp
    P("qd", "image", "", "MZQ image or directory"),
    B("qd", "write_protected", "false", "Write protected"),
    // ramdisk.cpp / pico_rd.cpp
    P("ramdisk", "image", "", "Image file (empty = RAM)"),
    S("ramdisk", "size", "65536", "Bytes or K/M, 64 KB pages"),   // cow_parse_size: 512K, 1M, hex
    B("ramdisk", "read_only", "false", "Write protected"),
    C("ramdisk", "mode", "auto", "auto|file|ram|cow", "Backing: file, RAM, cow"),
    P("pico_rd", "image", "", "Image file (empty = RAM)"),
    S("pico_rd", "size", "65536", "Bytes or K/M"),
    B("pico_rd", "read_only", "false", "Write protected"),
    C("pico_rd", "mode", "auto", "auto|file|ram|cow", "Backing: file, RAM, cow"),
    // cow_disk.cpp (mode=cow, ramdisk and pico_rd)
    I("cow", "cow_pool", 1, 255, "72", "cow: RAM pool in KB"),
    C("cow", "learn", "auto", "auto|true|false|frozen", "cow: write back to image"),
    I("cow", "learn_converge", 1, 1000, "2", "cow: sessions until learned"),
    I("cow", "learn_freeze_after", 0, 1000, "0", "cow: freeze after N (0=no)"),
    I("cow", "learn_batch", 1, 32, "4", "cow: blocks per write-back"),
    I("cow", "learn_reserve", 0, 255, "0", "cow: slots kept free"),
    I("cow", "learn_cap", 0, 1048576, "1024", "cow: wear cap (blocks)"),
    I("cow", "learn_sync", 1, 4096, "64", "cow: blocks per map sync"),
    I("cow", "learn_sync_ms", 100, 600000, "2000", "cow: idle ms before sync"),
    // sn76489.cpp
    I("psg", "volume", 0, 100, "20", "Volume (0-100)"),
    I("psg", "tone0_pan", 0, 100, "20", "Tone 1 pan (0 L - 100 R)"),
    I("psg", "tone1_pan", 0, 100, "80", "Tone 2 pan (0 L - 100 R)"),
    I("psg", "tone2_pan", 0, 100, "40", "Tone 3 pan (0 L - 100 R)"),
    I("psg", "noise_pan", 0, 100, "60", "Noise pan (0 L - 100 R)"),
    // ctc.cpp
    I("ctc", "volume", 0, 100, "20", "Volume (0-100)"),
    I("ctc", "pan", 0, 100, "50", "Pan (0 L - 100 R)"),
    // device.cpp: [cloud]
    S("cloud", "wifi_ssid", "", "Network name"),
    S("cloud", "wifi_password", "", "Password (none = open)"),
    S("cloud", "net_relay", "api.mzpico.com", "NET relay host"),
    I("cloud", "net_port", 1, 65535, "80", "NET relay port"),
    // clock.cpp (every board: the zone also dates files; NTP on Pico W)
    S("clock", "timezone", "", "POSIX TZ, empty: Central EU"),
#ifdef USE_PICO_W   // NTP needs WiFi: offered on Pico W builds only
    S("clock", "ntp_server", "pool.ntp.org", "NTP server, off = no sync"),
#endif
    // device.cpp: every device section
    B("*", "enabled", "true", "Device switched on"),
    { "*", "base_port", INI_PORT, 0, 255, "", "", "First I/O port (hex)" },
    S("*", "read_ports", "", "Read ports list (advanced)"),
    S("*", "write_ports", "", "Write ports list (advanced)"),
};

#undef B
#undef I
#undef C
#undef S
#undef P

int ini_section_count() { return (int)(sizeof(SECTIONS) / sizeof(SECTIONS[0])); }
const IniSection& ini_section(int i) { return SECTIONS[i]; }
int ini_key_count() { return (int)(sizeof(KEYS) / sizeof(KEYS[0])); }
const IniKey& ini_key(int i) { return KEYS[i]; }

const IniSection* ini_section_find(const char* type) {
    for (int i = 0; i < ini_section_count(); i++)
        if (!strcmp(SECTIONS[i].name, type)) return &SECTIONS[i];
    return nullptr;
}

bool ini_section_supported(const IniSection& s) {
#ifndef BOARD_DELUXE
    if (s.board == 1) return false;
#endif
#ifndef USE_PICO_W
    if (s.board == 2) return false;
#endif
    return true;
}

static bool applies(const IniKey& k, const char* type, const IniSection* s) {
    if (!strcmp(k.sec, type)) return true;
    if (!strcmp(k.sec, "cow")) return !strcmp(type, "ramdisk") || !strcmp(type, "pico_rd");
    if (!strcmp(k.sec, "*")) {
        if (!s || !s->device) return false;
        // ctc sits on fixed system ports: base_port does not apply
        if (!strcmp(type, "ctc") && strcmp(k.key, "enabled")) return false;
        return true;
    }
    return false;
}

const IniKey* ini_key_for(const char* type, int i) {
    const IniSection* s = ini_section_find(type);
    for (int k = 0; k < ini_key_count(); k++)
        if (applies(KEYS[k], type, s) && i-- == 0) return &KEYS[k];
    return nullptr;
}
