// Which pages of Settings hold unsaved changes (form::changed_pages): the
// stars in the page list, and "is anything unsaved at all".
//
// The rule: a key belongs to the first page in the page list on which it can
// be changed; Devices, whose "All settings" has them all, comes last. So a RAM
// disk's `enabled` is the RAMdisk page's, although Devices has the switch too.
// A section line is a device's switch as well (it runs because it is there)
// and goes with it. A page this board does not have leaves its keys to
// Devices.
#include "setup_form.hpp"
#include "setup_form_int.hpp"
#include "ini_catalog.hpp"
#include "dev_ports.hpp"
#include "clock.hpp"               // CLOCK_DEFAULT_TZ
#include "setup_page_menu.hpp"
#include "setup_page_ramdisks.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace form {

enum Owner : uint8_t { WIFI, SOUND, DRIVES, RAMDISK, CLOCK, MENU, DEVICES, OWNERS };

static uint16_t page_bit(Owner o) {
    int i = -1;
    switch (o) {
    case WIFI: i = page_index(K_WIFI, nullptr); break;
    case SOUND: i = page_index(K_SOUND, nullptr); break;
    case DRIVES: i = page_index(K_FORM, "Drives"); break;
    case RAMDISK: i = page_index(K_FORM, rdpage::PAGE); break;
    case CLOCK: i = page_index(K_CLOCK, nullptr); break;
    case MENU: i = page_index(K_FORM, menu_page::LIST); break;
    default: break;
    }
    if (i < 0) i = page_index(K_FORM, "Devices");
    return (uint16_t)(1u << (i < 0 ? 0 : i));
}

static bool one_of(const char* key, const char* const* list) {
    for (; *list; list++) if (!strcasecmp(key, *list)) return true;
    return false;
}

// "image_disk1".."4" and the like
static bool numbered(const char* key, const char* stem) {
    const size_t n = strlen(stem);
    return !strncasecmp(key, stem, n) && key[n] >= '1' && key[n] <= '4' && !key[n + 1];
}

// type: the section's; first: it is the first section of its type (the RAMdisk
// and Menu pages work on that one)
static Owner owner_of(const char* type, bool first, const char* key) {
    static const char* const sound[] = { "volume", "pan", "tone0_pan", "tone1_pan", "tone2_pan", "noise_pan", nullptr };
    static const char* const disk[] = { "enabled", "size", "image", "mode", "read_only", "cow_pool", "learn", "learn_converge", "learn_freeze_after", nullptr };
    if (!strcmp(type, "cloud")) return WIFI;
    if (!strcmp(type, "clock")) return CLOCK;
    if (!strcmp(type, "menu")) return MENU;
    if ((!strcmp(type, "psg") || !strcmp(type, "ctc")) && one_of(key, sound)) return SOUND;
    if (!strcmp(type, "fdc") && (numbered(key, "image_disk") || numbered(key, "fs_disk") || numbered(key, "write_protected"))) return DRIVES;
    if (!strcmp(type, "qd") && (!strcasecmp(key, "image") || !strcasecmp(key, "write_protected"))) return DRIVES;
    if (first && (!strcmp(type, "pico_rd") || !strcmp(type, "ramdisk")) && one_of(key, disk)) return RAMDISK;
    if (first && !strcmp(type, "sramdisk") && !strcasecmp(key, "image")) return MENU;
    return DEVICES;
}

static bool number(const char* v, long& n) {
    char* end;
    n = strtol(v, &end, 0);                     // as iniparser_getint: 0x.., 0..
    return end != v && !*end;
}

// The value as the firmware reads it: "yes" is "1", "0xD8" is "216". false:
// the line says what holds without it. So a slider moved and moved back, or a
// switch, is no change whether the file spells the default out or not
static bool canonical(const char* type, const char* key, std::string& v) {
    const IniKey* k = nullptr;
    for (int i = 0; (k = ini_key_for(type, i)) != nullptr; i++) if (!strcasecmp(k->key, key)) break;
    if (!k) return true;
    const char* d = k->dflt;
    char t[12];
    long n, m;
    switch (k->type) {
    case INI_BOOL: {
        const int b = bool_of(v.c_str());
        if (b == 2 || (*d && b == bool_of(d))) return false;
        v = b ? "1" : "0";
        return true;
    }
    case INI_PORT: {
        const DevPortInfo* p = dev_port_find(type);
        if (v.empty()) return false;
        if (!number(v.c_str(), n)) return true;
        if (p && n == (p->nwrite ? p->wr[0] : p->rd[0])) return false;
        break;
    }
    case INI_INT:
        n = strtol(v.c_str(), nullptr, 0);                   // iniparser_getint: nothing at all is 0
        if (number(d, m) && n == m) return false;
        break;
    case INI_CHOICE:
        return !v.empty() && strcasecmp(v.c_str(), d);
    default:
        if (v.empty()) return false;
        if (!strcmp(k->key, "size")) return true;            // without it a disk has its image's size
        if (!strcmp(k->key, "timezone")) d = CLOCK_DEFAULT_TZ;
        return !*d || v != d;
    }
    snprintf(t, sizeof(t), "%ld", n);
    v = t;
    return true;
}

// What an ini says, per page, as 64-bit sums (FNV-1a of the lines). The order
// counts for the entries of [menu] and for the sections (the order devices
// start in); the other keys of a section mean the same in any order, so a key
// that was removed and set again is no change. A key that is there twice is
// what iniparser makes of it: the last value, in the first one's place. Line
// ends, spacing, quotes and comments are not looked at.
struct Sums { uint64_t page[OWNERS]; uint64_t devices; };

static constexpr uint64_t FNV = 1469598103934665603ull;
static uint64_t fnv(uint64_t h, const char* s, bool fold) {
    do {
        const char c = *s;
        h = (h ^ (uint8_t)(fold && c >= 'A' && c <= 'Z' ? c + 32 : c)) * 1099511628211ull;
    } while (*s++);                             // with the NUL: "ab","c" is not "a","bc"
    return h;
}

static uint64_t key_hash(const std::string& sec, const std::string& key) {
    return fnv(fnv(FNV, sec.c_str(), true), key.c_str(), true);
}

// false: no memory
static bool sum(const char* ini, Sums& s) {
    // every key of the text, to know the ones that are there twice
    unsigned n = 0, at = 0;
    for (const char* p = ini; (p = strchr(p, '=')) != nullptr; p++) n++;
    uint64_t* const keys = static_cast<uint64_t*>(malloc((n + 1) * sizeof(uint64_t)));
    if (!keys) return false;
    static std::string a, v, sec, type, seen[3];   // not on the core-1 stack
    static const char* const firsts[3] = { "pico_rd", "ramdisk", "sramdisk" };
    n = 0;
    sec.clear();
    for (const char* p = ini; *p; ) {
        const char* nl = strchr(p, '\n');
        const int t = ini_line(p, nl ? nl : p + strlen(p), a, v);
        if (t == 1) sec = a;
        else if (t == 2) keys[n++] = key_hash(sec, a);
        if (!nl) break;
        p = nl + 1;
    }
    memset(&s, 0, sizeof(s));
    for (auto& e : seen) e.clear();
    sec.clear();
    type.clear();
    bool device = false, first = true;
    for (const char* p = ini; *p; ) {
        const char* nl = strchr(p, '\n');
        const int t = ini_line(p, nl ? nl : p + strlen(p), a, v);
        if (t == 1) {
            sec = a;
            type = section_type(a);
            const IniSection* k = ini_section_find(type.c_str());
            device = k && k->device;
            first = true;
            for (int i = 0; i < 3; i++) {
                if (type != firsts[i]) continue;
                if (seen[i].empty()) seen[i] = a;
                first = !strcasecmp(seen[i].c_str(), a.c_str());
            }
            uint64_t& h = s.page[owner_of(type.c_str(), first, "enabled")];
            h = fnv(h, a.c_str(), true);
            if (device) s.devices = fnv(s.devices, a.c_str(), true);
        } else if (t == 2) {
            const uint64_t h = keys[at];
            bool before = false, after = false;
            for (unsigned i = 0; i < n; i++) if (keys[i] == h) { if (i < at) before = true; else if (i > at) after = true; }
            at++;
            if (after && !before) ini_value(ini, sec.c_str(), a.c_str(), v);
            if (!before && canonical(type.c_str(), a.c_str(), v)) {
                const Owner o = owner_of(type.c_str(), first, a.c_str());
                if (o == MENU && type == "menu") s.page[o] = fnv(fnv(s.page[o] ^ FNV, a.c_str(), true), v.c_str(), false);
                else s.page[o] += fnv(h, v.c_str(), false);
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    free(keys);
    return true;
}

uint16_t changed_pages(const char* ini, const char* file) {
    if (!file) return page_bit(DEVICES);
    static Sums x, y;                           // not on the core-1 stack
    if (!sum(ini, x) || !sum(file, y)) return page_bit(DEVICES);   // cannot tell: unsaved
    uint16_t m = 0;
    for (unsigned o = 0; o < OWNERS; o++) if (x.page[o] != y.page[o]) m |= page_bit((Owner)o);
    // the same sections and keys, but the devices start in another order
    if (!m && x.devices != y.devices) m = page_bit(DEVICES);
    return m;
}

}  // namespace form
