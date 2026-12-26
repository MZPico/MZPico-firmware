// A save of Settings' unsaved changes on a full flash:/ - the unicard device
// (unicard.cpp, unicard_draft.cpp) over the real FatFS and flash_fs of
// test.cpp: refused as "full", nothing lost, saved once there is room.
#include "unicard.hpp"
#include "device.hpp"
#include "config.hpp"
#include "file.hpp"
#include "ff_full.hpp"
#include "ini_check.hpp"
#include <cstdio>
#include <cstring>

FDCDevice* fdc = nullptr; QDDevice* qd = nullptr;
DEV_ENTRY devices[MAX_DEVICES]; uint8_t device_count = 0;
std::vector<std::pair<std::string, SectionConfig>> picoConfig;
std::string picoConfigPath;
void ini_check_env(IniCheckEnv& e) { e = IniCheckEnv(); e.heap_total = 187 * 1024; }

static UnicardDevice* dev;
static void cmd(uint8_t c) { dev->getWriteMappings()[0].fn(dev, 0x50, c, 0); }
static void wr(uint8_t b) { dev->getWriteMappings()[1].fn(dev, 0x51, b, 0); }
static void wstr(const char* s) { while (*s) wr((uint8_t)*s++); wr(0x0D); }
static uint32_t status() { uint32_t v = 0; for (int i = 0; i < 4; i++) { uint8_t b = 0; dev->getReadMappings()[0].fn(dev, 0x50, &b, 0); v = v << 8 | b; } return v; }
static uint32_t fcmd(uint8_t op, uint8_t n) { cmd(uc::cmdX_FORM); wr(op); wr(n); for (int i = 0; i < 4; i++) wstr(""); return status(); }

void draft_open(const char* path) {
    if (!device_count) { strcpy(devices[0].name, "sd"); strcpy(devices[1].name, "flash"); device_count = 2; }
    if (!dev) { dev = new UnicardDevice(); dev->init(); }
    picoConfigPath = path;
    fcmd(form::OP_PAGES, 0);
}
bool draft_set(const char* sec, const char* key, const char* val) {
    cmd(uc::cmdX_SETCONFIG); wstr(sec); wstr(key); wstr(val);
    return (status() >> 24 & 0x80) == 0;
}
// The Config page: "place", "previous", "default"
bool draft_config(const char* key) {
    cmd(uc::cmdX_FORM); wr(form::OP_SET); wr(0); wstr("Config"); wstr(""); wstr(key); wstr("");
    if (status() >> 24 & 0x80) return false;
    uint8_t code = 1, b; for (unsigned i = 0; i < form::RESULT_SIZE; i++) { dev->getReadMappings()[1].fn(dev, 0x51, &b, 0); if (!i) code = b; }
    return code == 0;
}
void draft_close() { fcmd(form::OP_DISCARD, 1); }
const char* draft_file() { return picoConfigPath.c_str(); }
// 0 = saved, else the FatFS code the Z80 is told
int draft_save() { const uint32_t s = fcmd(form::OP_SAVE, 0); return s >> 24 & 0x80 ? (int)(s & 0xFF) : 0; }
bool draft_unsaved() { cmd(uc::cmdX_FORM); wr(form::OP_ROWS); wr(0); wstr("ini"); for (int i = 0; i < 3; i++) wstr(""); status();
    uint8_t h[4]; for (auto& b : h) dev->getReadMappings()[1].fn(dev, 0x51, &b, 0); return h[3] || h[1] & 0xF0; }
