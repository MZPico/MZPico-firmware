// Settings: the RAM disks page. See setup_page_ramdisks.hpp.
//
// A disk is read from the ini into a Disk (the keys of its section, as
// text), a change edits a copy, and the difference of the two is what gets
// written - so a choice that takes several keys ("in a file" = image and
// size, "image+RAM" = mode=cow and a flash:/ image) is one step for the
// user, and the fit check sees the configuration the change would leave.
#include "setup_page_ramdisks.hpp"
#include "setup_form_int.hpp"
#include "setup_page_sram.hpp"
#include "ini_catalog.hpp"
#include "ini_check.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <memory>
#include <new>
#include <utility>
#include <vector>

namespace rdpage {

using form::Field;
using form::Plan;
using form::PAGE_W;
using form::put;
using form::two_col;
using form::refuse;

const char PAGE[] = "RAMdisk";         // 7 characters: what the page list has room for
static const char ADV[] = "rdadv=";           // + the section: the cow details
static constexpr unsigned COL = 12;           // "  Read only " - the value column of a disk's rows
static constexpr uint32_t K64 = 65536;
static constexpr uint32_t COW_POOL_KB = 72;   // cow_disk.cpp COW_DEFAULT_POOL_KB
// Never given to an image: saving a setting writes a second copy of the ini
// before the old one goes. A volume filled to the brim saves nothing any more
static constexpr uint32_t DISK_RESERVE_KB = 16;

// FatFS runs below these functions (the image's f_stat, f_getfree) on a bus
// handler's stack (docs/design/core-stacks.md): the frames stay small and
// apart, the working set is on the heap (Work)
#define NOINLINE __attribute__((noinline))

enum Backing : uint8_t { B_RAM = 0, B_FILE = 1, B_COW = 2 };
enum RowKind : uint8_t { R_ON, R_SIZE, R_BACK, R_IMAGE, R_RO, R_FIT, R_ADV };

// The sizes offered; a disk in RAM gets the first two (the Pico has 264 KB)
static const uint32_t SIZES[] = { K64, 2 * K64, 4 * K64, 8 * K64, 16 * K64 };

struct Disk {
    const char* type = "";
    std::string sec;                  // its section (not in the file: the type's name)
    bool usable = false;              // this board runs the type
    bool there = false;               // the ini has the section
    int order = 0;                    // its place in the file (the first cow disk gets the card's one)
    std::vector<std::pair<std::string, std::string>> kv;   // its keys, the last definition of each
    // the image, as the card sees it now
    int st = ST_MISSING;
    uint32_t fsize = 0;

    const char* get(const char* key) const {
        for (const auto& e : kv) if (!strcasecmp(e.first.c_str(), key)) return e.second.c_str();
        return "";
    }
    bool has(const char* key) const { return get(key)[0] != 0; }
    void set(const char* key, const std::string& v) {
        for (auto& e : kv) if (!strcasecmp(e.first.c_str(), key)) { e.second = v; return; }
        kv.emplace_back(key, v);
    }
    bool paged() const { return type[0] == 'r'; }
    // as boot reads them (iniparser_getboolean: the first character)
    bool on() const {
        const char c = get("enabled")[0];
        return there && usable && !(c == 'n' || c == 'N' || c == '0' || c == 'f' || c == 'F');
    }
    bool ro() const {
        const char c = get("read_only")[0];
        return c == 'y' || c == 'Y' || c == '1' || c == 't' || c == 'T';
    }
    bool cow() const { return !strcasecmp(get("mode"), "cow"); }
    const char* image() const { return get("image"); }
    Backing backing() const { return cow() ? B_COW : image()[0] ? B_FILE : B_RAM; }
    bool on_flash() const { return !strncasecmp(image(), "flash:", 6); }
    uint32_t pool() const {
        if (!has("cow_pool")) return COW_POOL_KB;
        const long v = strtol(get("cow_pool"), nullptr, 0);
        return v < 1 ? 1 : v > 255 ? 255 : (uint32_t)v;
    }
    // cow_parse_size: bytes, K/M, hex
    uint32_t size_key() const {
        const char* s = get("size");
        if (!*s) return 0;
        char* end = nullptr;
        unsigned long v = strtoul(s, &end, 0);
        while (*end == ' ') end++;
        if (*end == 'k' || *end == 'K') v <<= 10;
        else if (*end == 'm' || *end == 'M') v <<= 20;
        return (uint32_t)v;
    }
    // The size boot gives the disk (RamDisk/PicoRD::readConfig, CowDisk::open);
    // 0: none - a PicoRD with an image that is not there and no size is skipped
    uint32_t size() const {
        const uint32_t k = size_key();
        const uint32_t pages = (k + 0xffff) & 0xffff0000u;
        if (cow()) return k ? pages : (st == ST_FILE && fsize) ? fsize : K64;
        if (paged()) return k ? pages : K64;
        if (k) return k;
        if (!image()[0]) return K64;
        return st == ST_FILE ? fsize : 0;
    }
    void probe() {
        st = ST_MISSING;
        fsize = 0;
        if (image()[0]) st = rd_stat(image(), &fsize);
    }
};

// -------------------- the fit estimate --------------------

uint32_t ram_need(uint8_t backing, uint32_t size, uint32_t pool_kb) {
    if (backing == B_RAM) return size + 8;                // the whole disk, one malloc
    // a FileSource: the FatFS file object with its sector buffer, the 128-byte cache
    if (backing == B_FILE) return 1024;
    // CowStore::ramBytes: the pool (1 KB blocks, 6 bytes of tables a slot),
    // 2 bytes a 512-byte sector, 1 a block, the hot lists; the object
    return pool_kb * 1030u + size / 256 + size / 1024 + 1024;
}

Fit ram_fit(uint32_t need, uint32_t has) {
    if (need < RAM_MARGIN / 2) return FIT_YES;
    if (need > has + RAM_MARGIN) return FIT_NO;
    if (need + RAM_MARGIN > has) return FIT_MAYBE;
    return FIT_YES;
}

struct Verdict {
    Fit ram = FIT_YES, disk = FIT_YES;
    uint32_t need = 0, has = 0;           // RAM, bytes
    uint32_t dneed = 0, dhas = 0;         // the image's volume, KB
    const char* why = nullptr;            // the image cannot be used at all: why
    char vol[8] = "";                     // "flash:/"
    Fit worst() const {
        if (ram == FIT_NO || disk == FIT_NO) return FIT_NO;
        if (ram == FIT_MAYBE || disk == FIT_MAYBE) return FIT_MAYBE;
        return ram == FIT_UNKNOWN ? FIT_UNKNOWN : FIT_YES;
    }
};

static uint32_t need_of(const Disk& d) { return ram_need(d.backing(), d.size(), d.pool()); }

// learn= as CowDisk::open reads it
static bool learn_off(const char* v) {
    return !strcasecmp(v, "false") || !strcasecmp(v, "0") || !strcasecmp(v, "no") || !strcasecmp(v, "off");
}

// The RAM half: d as if it were switched on, next to o as it is.
// ram: rd_ram_free()
static void judge_ram(const Disk& d, const Disk& o, uint32_t ram, Verdict& v) {
    v.need = need_of(d);
    if (!ram) { v.ram = FIT_UNKNOWN; return; }
    const uint32_t other = o.on() ? need_of(o) : 0;
    v.has = ram > other ? ram - other : 0;
    v.ram = ram_fit(v.need, v.has);
}

NOINLINE static void judge(const Disk& d, const Disk& o, uint32_t ram, Verdict& v) {
    v = Verdict();
    judge_ram(d, o, ram, v);
    const Backing b = d.backing();
    if (b == B_RAM) return;
    const char* img = d.image();
    const char* colon = strchr(img, ':');
    snprintf(v.vol, sizeof(v.vol), "%.*s:/", colon && colon - img <= 5 ? (int)(colon - img) : 0, img);
    if (b == B_COW && !img[0]) v.why = "image+RAM needs an image";
    else if (b == B_COW && !d.on_flash()) v.why = "The image must be on flash:/";
    else if (b == B_COW && o.on() && o.cow() && o.order < d.order) v.why = "Only one image+RAM disk";
    else if (b == B_COW && d.st == ST_MISSING && learn_off(d.get("learn"))) v.why = "No image and learning is off";
    else if (d.st == ST_NO_VOLUME) v.why = strncasecmp(img, "sd:", 3) ? "No such volume" : "sd:/ is not there (no card)";
    else if (d.st == ST_NO_DIR) v.why = "Folder not found";
    else if (d.st == ST_DIR) v.why = "The image is a folder";
    else if (!d.size()) v.why = "No image file and no size";
    if (v.why) { v.disk = FIT_NO; return; }
    const uint32_t size = d.size(), have = d.st == ST_FILE ? d.fsize : 0;
    v.dneed = size > have ? (size - have + 1023) >> 10 : 0;
    if (!v.dneed) return;                 // the file is there, as long as the disk
    if (!rd_vol_free_kb(img, &v.dhas)) { v.why = "No such volume"; v.disk = FIT_NO; return; }
    // what is left for this image: the reserve and the other disk's image, if
    // that one is still to be made on the same volume, come first
    uint32_t taken = DISK_RESERVE_KB;
    if (o.on() && o.backing() != B_RAM && !strncasecmp(o.image(), img, static_cast<size_t>(colon - img) + 1) && strcasecmp(o.image(), img)) {
        const uint32_t osize = o.size(), ohave = o.st == ST_FILE ? o.fsize : 0;
        if ((o.st == ST_FILE || o.st == ST_MISSING) && osize > ohave) taken += (osize - ohave + 1023) >> 10;
    }
    v.dhas = v.dhas > taken ? v.dhas - taken : 0;
    v.disk = v.dneed > v.dhas ? FIT_NO : FIT_YES;
}

// -------------------- texts --------------------

// A disk's size: "64K", "1M", "100000" - also what goes into the ini
static std::string size_text(uint32_t bytes) {
    char t[16];
    if (bytes && !(bytes & 0xfffff)) snprintf(t, sizeof(t), "%luM", (unsigned long)(bytes >> 20));
    else if (bytes && !(bytes & 0x3ff)) snprintf(t, sizeof(t), "%luK", (unsigned long)(bytes >> 10));
    else snprintf(t, sizeof(t), "%lu", (unsigned long)bytes);
    return t;
}

// An amount in a sentence: "64K", "1.1M", "29G"
static std::string kb_text(uint32_t kb) {
    char t[16];
    if (kb < 1000) snprintf(t, sizeof(t), "%luK", (unsigned long)kb);
    else if (kb < 1000UL * 1024UL) snprintf(t, sizeof(t), "%lu.%luM", (unsigned long)(kb >> 10), (unsigned long)((kb & 1023) * 10 / 1024));
    else snprintf(t, sizeof(t), "%luG", (unsigned long)(kb >> 20));
    return t;
}

NOINLINE static void ram_line(const Verdict& v, char* o) {     // o[29]
    if (v.ram == FIT_UNKNOWN) snprintf(o, 29, "RAM: needs %s", kb_text((v.need + 512) >> 10).c_str());
    else snprintf(o, 29, "RAM: needs %s, has %s", kb_text((v.need + 512) >> 10).c_str(), kb_text(v.has >> 10).c_str());
}

NOINLINE static void disk_line(const Verdict& v, char* o) {    // o[29]
    if (v.why) put(o, v.why, 28);
    else if (!v.vol[0]) o[0] = 0;
    else if (!v.dneed) snprintf(o, 29, "%s the image is there", v.vol);
    else snprintf(o, 29, "%s needs %s, has %s", v.vol, kb_text(v.dneed).c_str(), kb_text(v.dhas).c_str());
}

void ram_refusal(uint32_t need, uint32_t has, char* o) {       // o[29]
    snprintf(o, 29, "Needs %s of RAM, has %s", kb_text((need + 512) >> 10).c_str(), kb_text(has >> 10).c_str());
}

void ram_text(uint32_t need, uint32_t has, bool known, char* o) {   // o[29]
    Verdict v;
    v.need = need;
    v.has = has;
    v.ram = known ? FIT_YES : FIT_UNKNOWN;
    ram_line(v, o);
}

static const char* backing_name(Backing b) {
    return b == B_RAM ? "RAM" : b == B_FILE ? "a file" : "image+RAM (cow)";
}

static const IniKey* cat_key(const char* type, const char* key) {
    const IniKey* k;
    for (int i = 0; (k = ini_key_for(type, i)) != nullptr; i++) if (!strcmp(k->key, key)) return k;
    return nullptr;
}

// -------------------- the ini --------------------

// What a call works on: the two disks as the file has them, the disk after
// the change (n), a candidate (t), the line parser's strings
struct Work {
    Disk d[2], n, t;
    std::string a, v;
    srpage::RamCopy copy;             // the SRAM card's copy in RAM (in_ram=true)
    uint32_t all = 0;                 // the heap of the next boot for the disks and that copy; 0 = not known
    uint32_t ram = 0;                 // ... and what the copy leaves for the disks; 0 = not known
};

// [0] the MZPico RAM disk, [1] the paged one: the first section of each type
NOINLINE static void load(const char* ini, Work& w) {
    Disk* const d = w.d;
    std::string& a = w.a;
    std::string& v = w.v;
    static const char* const types[2] = { "pico_rd", "ramdisk" };
    for (int i = 0; i < 2; i++) {
        d[i].type = types[i];
        d[i].sec = types[i];
        const IniSection* s = ini_section_find(types[i]);
        d[i].usable = s && ini_section_supported(*s);
        d[i].order = 1000 + i;
    }
    int cur = -1, n = 0;
    for (const char* p = ini; p && *p; ) {
        const char* nl = strchr(p, '\n');
        const char* e = nl ? nl : p + strlen(p);
        const int t = form::ini_line(p, e, a, v);
        if (t == 1) {
            cur = -1;
            n++;
            const std::string type = form::section_type(a);
            for (int i = 0; i < 2; i++) {
                if (type != d[i].type) continue;
                if (!d[i].there) { d[i].there = true; d[i].sec = a; d[i].order = n; cur = i; }
                else if (!strcasecmp(a.c_str(), d[i].sec.c_str())) cur = i;
            }
        } else if (t == 2 && cur >= 0) d[cur].set(a.c_str(), v);
        if (!nl) break;
        p = nl + 1;
    }
    for (int i = 0; i < 2; i++) if (d[i].usable && d[i].there) d[i].probe();
    srpage::ram_copy(ini, w.copy);
    w.all = rd_ram_free(ini, d[0].sec.c_str(), d[1].sec.c_str());
    if (w.all) w.all += w.copy.held;
    w.ram = w.all > w.copy.need ? w.all - w.copy.need : w.all ? 1 : 0;
}

static Work* work(const char* ini) {
    Work* w = new (std::nothrow) Work;
    if (w) load(ini, *w);
    return w;
}

// One record: need next to the needs of the others on this heap (all). one,
// copy: what the other RAM disk and the SRAM card's copy take of it
NOINLINE static void verdict(IniDiskRam& r, const char* sec, uint32_t need, uint32_t all, uint32_t one, uint32_t copy) {
    const uint32_t others = one + copy;
    put(r.sec, sec, sizeof(r.sec) - 1);
    r.need = need;
    r.all = all;
    r.has = all > others ? all - others : 0;
    r.fit = ram_fit(need, r.has);
    // too big only together with the others: which one is in the way
    r.with = INI_RAM_ALONE;
    if (r.fit == FIT_NO && ram_fit(need, all) != FIT_NO)
        r.with = copy && ram_fit(need, all > one ? all - one : 0) != FIT_NO ? INI_RAM_WITH_COPY : INI_RAM_WITH_DISK;
}

int ram_verdicts(const char* ini, uint32_t held, IniDiskRam out[INI_RAM_JUDGED]) {
    const std::unique_ptr<Work> w(work(ini));
    if (!w || !w->all) return 0;
    const uint32_t all = w->all + held;
    uint32_t need[2];
    for (int i = 0; i < 2; i++) need[i] = w->d[i].on() ? need_of(w->d[i]) : 0;
    int n = 0;
    for (int i = 0; i < 2; i++)
        if (need[i]) verdict(out[n++], w->d[i].sec.c_str(), need[i], all, need[1 - i], w->copy.need);
    if (w->copy.need) verdict(out[n++], w->copy.sec, w->copy.need, all, need[0] + need[1], 0);
    return n;
}

// For the SRAM card's own page: what the RAM disks that are on leave
bool ram_beside_disks(const char* ini, uint32_t& has) {
    const std::unique_ptr<Work> w(work(ini));
    if (!w || !w->all) return false;
    uint32_t need = 0;
    for (int i = 0; i < 2; i++) if (w->d[i].on()) need += need_of(w->d[i]);
    has = w->all > need ? w->all - need : 0;
    return true;
}

static int find(const Disk d[2], const char* sec) {
    for (int i = 0; i < 2; i++) if (!strcasecmp(d[i].sec.c_str(), sec)) return i;
    return -1;
}

// -------------------- the page --------------------

static unsigned rows_of(const Disk& d, RowKind* out) {
    unsigned n = 0;
    out[n++] = R_ON;
    if (!d.usable || !d.there) return n;
    out[n++] = R_SIZE;
    out[n++] = R_BACK;
    if (d.backing() != B_RAM) out[n++] = R_IMAGE;
    out[n++] = R_RO;
    out[n++] = R_FIT;
    if (d.cow()) out[n++] = R_ADV;
    return n;
}

NOINLINE static void emit(const Disk& d, const Disk& o, uint32_t ram, RowKind kind, form::Sink sink, void* user) {
    Field& f = form::blank(0);
    put(f.sec, d.sec.c_str(), 31);
    const bool on = d.on();
    const uint8_t dim = on ? 0 : form::F_DIM;
    const Backing b = d.backing();
    Verdict v;
    if (kind == R_SIZE || kind == R_FIT) judge(d, o, ram, v);
    switch (kind) {
    case R_ON: {
        const IniSection* s = ini_section_find(d.type);
        f.widget = form::W_TOGGLE;
        two_col(f.text, s ? s->desc : d.type, 19, !d.usable ? "(Deluxe)" : on ? "on" : "off");
        f.num = on;
        f.flags = dim | (d.has("enabled") ? form::F_SET : 0);
        strcpy(f.key, "enabled");
        if (!d.usable) {
            f.flags |= form::F_LOCK;
            strcpy(f.edit, "Needs the Deluxe board");
            strcpy(f.line1, "Needs the Deluxe board");
        } else if (!d.there) {
            strcpy(f.line1, "Not in the ini: CR adds it");
            strcpy(f.line2, "Applies after a restart");
        } else {
            snprintf(f.line1, sizeof(f.line1), "[%.9s] %s, %s", d.sec.c_str(), d.size() ? size_text(d.size()).c_str() : "no size",
                     b == B_RAM ? "in RAM" : b == B_FILE ? "in a file" : "image+RAM");
            strcpy(f.line2, "Applies after a restart");
        }
        break;
    }
    case R_SIZE:
        f.widget = form::W_CHOICE;
        two_col(f.text, "  Size", COL, d.size() ? size_text(d.size()).c_str() : "not set");
        f.flags = dim | (d.has("size") ? form::F_SET : 0);
        strcpy(f.key, "size");
        if (b == B_FILE) disk_line(v, f.line1); else ram_line(v, f.line1);
        strcpy(f.line2, !d.paged() ? "CR: the next size" : d.size() >= 2 * K64 ? "CR: next size (64K pages)" : "CR: next. Paging needs 128K+");
        break;
    case R_BACK:
        f.widget = form::W_CHOICE;
        two_col(f.text, "  Storage", COL, backing_name(b));
        f.flags = dim | (b != B_RAM ? form::F_SET : 0);
        strcpy(f.key, "storage");
        strcpy(f.line1, b == B_RAM ? "Fast. Empty after power-off" : b == B_FILE ? "Kept in a file. Slower" : "Flash image, changes in RAM");
        strcpy(f.line2, "CR: RAM, a file, image+RAM");
        break;
    case R_IMAGE: {
        const char* img = d.image();
        f.widget = form::W_FILE;
        two_col(f.text, "  Image", COL, img[0] ? img : "(none)");
        f.flags = dim | (img[0] ? form::F_SET : 0);
        f.aux[0] = 0;                          // pick::A_ANY: any file
        strcpy(f.key, "image");
        if (strlen(img) > 63) { f.flags |= form::F_LOCK; strcpy(f.edit, "Too long: edit it on a PC"); }
        else strcpy(f.edit, img);
        snprintf(f.line1, sizeof(f.line1), "= %.26s", img);
        strcpy(f.line2, b == B_COW ? "A file on flash:/. CR picks" : "CR picks a file, F2 types");
        break;
    }
    case R_RO:
        f.widget = form::W_TOGGLE;
        two_col(f.text, "  Read only", COL, d.ro() ? "yes" : "no");
        f.num = d.ro();
        f.flags = dim | (d.has("read_only") ? form::F_SET : 0);
        strcpy(f.key, "read_only");
        strcpy(f.line2, "The MZ-800 cannot change it");
        break;
    case R_FIT: {
        f.widget = form::W_INFO;
        const Fit w = v.worst();
        char t[20];
        if (w == FIT_NO && v.ram == FIT_NO) strcpy(t, "no: RAM is short");
        else if (w == FIT_NO && v.why) strcpy(t, "no: see below");
        else if (w == FIT_NO) snprintf(t, sizeof(t), "no: %s full", v.vol);
        else strcpy(t, w == FIT_MAYBE ? "maybe not" : w == FIT_UNKNOWN ? "not known" : "yes");
        two_col(f.text, "  Fits?", COL, t);
        f.flags = dim;
        ram_line(v, f.line1);
        if (b == B_RAM) strcpy(f.line2, "At the card's next start");
        else disk_line(v, f.line2);
        break;
    }
    case R_ADV:
        f.widget = form::W_LINK;
        strcpy(f.text, "  Advanced...");
        f.flags = dim;
        snprintf(f.key, sizeof(f.key), "%s%.25s", ADV, d.sec.c_str());
        strcpy(f.line2, "Pool size, learning");
        break;
    }
    sink(f, user);
}

NOINLINE static bool build_main(const form::Ctx& c, form::Header& h, form::Sink sink, void* user) {
    h.flags = form::PF_LIST;
    strcpy(h.title, "RAM disks (after a restart)");
    if (!sink) return true;
    const std::unique_ptr<Work> w(work(c.ini));
    if (!w) return false;
    const Disk* const d = w->d;
    const uint32_t ram = w->ram;
    RowKind kinds[8];
    for (int i = 0; i < 2; i++) {
        const unsigned n = rows_of(d[i], kinds);
        for (unsigned k = 0; k < n; k++) emit(d[i], d[1 - i], ram, kinds[k], sink, user);
    }
    return true;
}

// The cow details of one disk: the catalog's keys under friendlier names
static const struct { const char* key; const char* label; const char* help; } ADV_ROWS[] = {
    { "cow_pool", "Pool, KB", "RAM for changes, KB (1-255)" },
    { "learn", "Learning", nullptr },
    { "learn_converge", "Learned after", "Starts without new changes" },
    { "learn_freeze_after", "Stop after", "Starts; 0 = keep learning" },
};

static const char* learn_help(const char* v) {
    if (!strcasecmp(v, "true")) return "Changes go into the image";
    if (!strcasecmp(v, "false")) return "The image stays as it is";
    if (!strcasecmp(v, "frozen")) return "Keeps what it has learned";
    return "On for images the card made";
}

NOINLINE static bool build_adv(const form::Ctx& c, const char* sec, form::Header& h, form::Sink sink, void* user) {
    const std::unique_ptr<Work> w(work(c.ini));
    if (!w) return false;
    const Disk* const d = w->d;
    const int i = find(d, sec);
    if (i < 0 || !d[i].usable || !d[i].there) return false;
    h.flags = form::PF_LIST;
    snprintf(h.title, sizeof(h.title), "[%.9s] image+RAM (cow)", d[i].sec.c_str());
    if (!sink) return true;
    Field& f = form::blank(0);
    for (const auto& r : ADV_ROWS) {
        const IniKey* k = cat_key(d[i].type, r.key);
        if (!k) continue;
        const bool set = d[i].has(r.key);
        const char* val = set ? d[i].get(r.key) : k->dflt;
        memset(&f, 0, sizeof(f));
        f.widget = k->type == INI_CHOICE ? form::W_CHOICE : form::W_NUMBER;
        two_col(f.text, r.label, 15, val);
        f.flags = set ? form::F_SET : form::F_DIM;
        put(f.sec, d[i].sec.c_str(), 31);
        strcpy(f.key, r.key);
        if (strlen(val) > 63) { f.flags |= form::F_LOCK; strcpy(f.edit, "Too long: edit it on a PC"); }
        else strcpy(f.edit, val);
        put(f.line1, r.help ? r.help : learn_help(val), 28);
        strcpy(f.line2, "Applies after a restart");
        sink(f, user);
    }
    Verdict v;
    judge(d[i], d[1 - i], w->ram, v);
    memset(&f, 0, sizeof(f));
    f.widget = form::W_INFO;
    two_col(f.text, "Fits in RAM?", 15, v.ram == FIT_NO ? "no" : v.ram == FIT_MAYBE ? "maybe not" : v.ram == FIT_UNKNOWN ? "not known" : "yes");
    put(f.sec, d[i].sec.c_str(), 31);
    ram_line(v, f.line1);
    strcpy(f.line2, "The pool plus its tables");
    sink(f, user);
    memset(&f, 0, sizeof(f));
    f.widget = form::W_LINK;
    strcpy(f.text, "All its settings...");
    put(f.sec, d[i].sec.c_str(), 31);
    snprintf(f.key, sizeof(f.key), "=%.30s", d[i].sec.c_str());
    strcpy(f.line1, "Fine tuning of learning");
    strcpy(f.line2, "As on the Options page");
    sink(f, user);
    return true;
}

bool is_page(const char* page) {
    return !strcmp(page, PAGE) || (!strncmp(page, ADV, sizeof(ADV) - 1) && page[sizeof(ADV) - 1]);
}

bool build(const form::Ctx& c, const char* page, form::Header& h, form::Sink sink, void* user) {
    if (!strcmp(page, PAGE)) return build_main(c, h, sink, user);
    return build_adv(c, page + sizeof(ADV) - 1, h, sink, user);
}

// -------------------- changes --------------------

// May n (the disk after the change) be saved? 0 yes, 1 yes but it may not
// fit, 2 no: msg says why. A disk that is off is not checked: switching it
// on is.
NOINLINE static int check(const Disk& n, const Disk& o, uint32_t ram, char* msg) {   // msg[29]
    if (!n.on()) return 0;
    Verdict v;
    judge(n, o, ram, v);
    if (n.cow() && o.on() && o.cow()) { strcpy(msg, "Only one image+RAM disk"); return 2; }
    if (v.why) { put(msg, v.why, 28); return 2; }
    if (v.ram == FIT_NO) {
        ram_refusal(v.need, v.has, msg);
        return 2;
    }
    if (v.disk == FIT_NO) { disk_line(v, msg); return 2; }
    if (v.ram == FIT_MAYBE || v.disk == FIT_MAYBE) { strcpy(msg, "Saved, but it may not fit"); return 1; }
    return 0;
}

static std::string default_image(const Disk& d) { return std::string("flash:/") + d.type + ".img"; }

// The disk kept somewhere else, with what that needs filled in
NOINLINE static void to_backing(Disk& n, const Disk& o, uint32_t ram, Backing b) {
    if (b == B_RAM) {
        n.set("mode", "");
        n.set("image", "");
        n.probe();
        // a size that only a file could hold: the largest that RAM can
        if (ram && ram_fit(need_of(n), ram - (o.on() && need_of(o) < ram ? need_of(o) : 0)) == FIT_NO) n.set("size", size_text(K64));
        return;
    }
    if (b == B_COW) {
        n.set("mode", "cow");
        if (!n.on_flash()) n.set("image", default_image(n));   // the card's flash-image backend
        n.probe();
        return;
    }
    n.set("mode", "");
    if (!n.image()[0]) n.set("image", default_image(n));
    n.probe();
    if (!n.size()) n.set("size", size_text(K64));               // no file to take the size from
}

struct Change { const char* key; std::string val; };

NOINLINE static void diff(const Disk& d, const Disk& n, std::vector<Change>& out) {
    // enabled first: it is what creates a section that is not in the file
    static const char* const keys[] = { "enabled", "image", "mode", "size", "read_only" };
    for (const char* k : keys)
        if (strcmp(d.get(k), n.get(k))) out.push_back({k, n.get(k)});
}

NOINLINE static bool plan_main(const form::Ctx& c, uint8_t act, const char* sec, const char* key, const char* value, Plan& p) {
    const std::unique_ptr<Work> wk(work(c.ini));
    if (!wk) return false;
    Disk* const d = wk->d;
    const int w = find(d, sec);
    if (w < 0 || !d[w].usable) return false;
    const Disk& old = d[w];
    const Disk& o = d[1 - w];
    const uint32_t ram = wk->ram;
    Disk& n = wk->n;
    Disk& t = wk->t;
    n = old;
    RowKind kind;
    char why[29] = "";
    const char* note = nullptr;
    bool sizing = true;                    // the change can make the disk not fit

    if (!strcasecmp(key, "enabled")) {
        kind = R_ON;
        if (act != form::ACT_NEXT && act != form::ACT_DEFAULT) return false;
        const bool on = act == form::ACT_DEFAULT || !old.on();
        if (!on) { n.set("enabled", "false"); sizing = false; }
        else {
            if (form::dev_on_clash(c.ini, old.sec.c_str(), p.msg)) { p.code = 1; return true; }
            if (old.there) n.set("enabled", "");
            else {
                // a new disk: the PicoRD as the default ini has it (a file on
                // flash:/, 64K), the paged one in RAM if that surely fits
                n.there = true;
                n.set("enabled", "true");
                t = n;
                to_backing(t, o, ram, B_FILE);
                Verdict v;
                judge(n, o, ram, v);
                if (n.paged() ? v.ram != FIT_YES : check(t, o, ram, why) < 2) n = t;
                why[0] = 0;
            }
        }
    } else if (!old.there) {
        return false;                      // its other rows are not shown yet
    } else if (!strcasecmp(key, "size")) {
        kind = R_SIZE;
        if (act == form::ACT_DEFAULT) n.set("size", "");
        else if (act == form::ACT_SET) {
            t = n;
            t.set("size", value);
            if (!t.size_key()) { refuse(p, "A size: 64K, 512K, 1M..."); return true; }
            n.set("size", size_text(t.size_key()));
        } else if (act == form::ACT_NEXT) {
            // the next size of the list that can be saved (a disk in RAM
            // has two, and a full volume must not end the round)
            const unsigned count = old.backing() == B_RAM ? 2 : 5;
            unsigned first = 0;
            while (first < count && SIZES[first] <= old.size()) first++;
            bool found = false;
            for (unsigned k = 0; k < count && !found; k++) {
                const uint32_t s = SIZES[(first + k) % count];
                if (s == old.size()) continue;
                t = old;
                t.set("size", size_text(s));
                char m[29] = "";
                if (check(t, o, ram, m) < 2) { n = t; found = true; }
                else if (!why[0]) strcpy(why, m);
            }
            if (!found) { refuse(p, why[0] ? why : "No other size"); return true; }
            why[0] = 0;
        } else return false;
    } else if (!strcasecmp(key, "storage")) {
        kind = R_BACK;
        if (act == form::ACT_DEFAULT) to_backing(n, o, ram, B_RAM);
        else if (act == form::ACT_NEXT) {
            bool found = false;
            for (unsigned k = 1; k < 3 && !found; k++) {
                t = old;
                to_backing(t, o, ram, (Backing)((old.backing() + k) % 3));
                char m[29] = "";
                if (check(t, o, ram, m) < 2) { n = t; found = true; }
                else if (!why[0]) strcpy(why, m);
            }
            if (!found) { refuse(p, why); return true; }
            why[0] = 0;
        } else return false;
    } else if (!strcasecmp(key, "image")) {
        kind = R_IMAGE;
        if (act != form::ACT_SET && act != form::ACT_DEFAULT) return false;
        if (act == form::ACT_DEFAULT || !value[0]) {
            to_backing(n, o, ram, B_RAM);      // no image: the disk is in RAM
            kind = R_BACK;
        } else {
            if (strlen(value) > 63) return false;
            n.set("image", value);
            if (n.cow() && !n.on_flash()) { refuse(p, "The image must be on flash:/"); return true; }
            n.probe();
            // an image that is there brings its size (a 512K image is a 512K disk)
            if (n.st == ST_FILE && n.fsize) {
                const uint32_t s = n.paged() || n.cow() ? (n.fsize + 0xffff) & 0xffff0000u : n.fsize;
                if (s != n.size_key()) { n.set("size", size_text(s)); note = "Saved: size is the image's"; }
            } else if (!n.size()) n.set("size", size_text(K64));
        }
    } else if (!strcasecmp(key, "read_only")) {
        kind = R_RO;
        sizing = false;
        if (act == form::ACT_NEXT) n.set("read_only", old.ro() ? "" : "true");
        else if (act == form::ACT_DEFAULT) n.set("read_only", "");
        else return false;
    } else return false;

    // back in RAM with a size only a file could hold: it was cut (to_backing)
    if (n.backing() == B_RAM && old.backing() != B_RAM && strcmp(n.get("size"), old.get("size"))) note = "Saved: 64K is what RAM holds";
    const int r = sizing ? check(n, o, ram, why) : 0;
    if (r == 2) { refuse(p, why); return true; }
    std::vector<Change> ch;
    diff(old, n, ch);
    // where the row is afterwards (the other disk's rows do not change)
    RowKind kinds[8];
    unsigned at = w ? rows_of(d[0], kinds) : 0;
    const unsigned cnt = rows_of(n, kinds);
    unsigned k = 0;
    while (k < cnt && kinds[k] != kind) k++;
    p.row = (uint8_t)(at + (k < cnt ? k : 0));
    if (ch.empty()) return true;           // as it was: nothing to write, nothing to say
    p.write = true;
    p.wsec = old.sec;
    p.wkey = ch[0].key;
    p.wval = ch[0].val;
    for (size_t i = 1; i < ch.size(); i++) p.more.push_back({old.sec, ch[i].key, ch[i].val});
    strcpy(p.msg, r == 1 ? why : note ? note : "Saved: restart on Config");
    return true;
}

// The cow details: plain keys of the section, with the catalog's ranges
// and choices (as the Options page takes them), plus the RAM check for the
// pool
NOINLINE static bool plan_adv(const form::Ctx& c, const char* page, uint8_t act, const char* key, const char* value, Plan& p) {
    const std::unique_ptr<Work> wk(work(c.ini));
    if (!wk) return false;
    const Disk* const d = wk->d;
    const int w = find(d, page + sizeof(ADV) - 1);
    if (w < 0 || !d[w].usable || !d[w].there) return false;
    const IniKey* k = nullptr;
    for (const auto& r : ADV_ROWS) if (!strcasecmp(key, r.key)) k = cat_key(d[w].type, r.key);
    if (!k) return false;
    Disk& n = wk->n;
    n = d[w];
    if (act == form::ACT_DEFAULT) n.set(k->key, "");
    else if (k->type == INI_CHOICE) {
        if (act != form::ACT_NEXT) return false;
        // the next of "auto|true|false|frozen"; auto = the key omitted
        const char* cur = n.has(k->key) ? n.get(k->key) : k->dflt;
        const size_t cl = strlen(cur);
        const char* next = k->choices;
        for (const char* q = k->choices; q; q = strchr(q, '|') ? strchr(q, '|') + 1 : nullptr) {
            const size_t l = strcspn(q, "|");
            if (l == cl && !strncasecmp(q, cur, l)) { if (q[l]) next = q + l + 1; break; }
        }
        const std::string v(next, strcspn(next, "|"));
        n.set(k->key, strcasecmp(v.c_str(), k->dflt) ? v : "");
    } else {
        if (act != form::ACT_SET) return false;
        if (value[0]) {
            char* end = nullptr;
            const long v = strtol(value, &end, 0);
            if (*end || value[0] == '-' || v < k->min || v > k->max) {
                p.code = 1;
                snprintf(p.msg, sizeof(p.msg), "Range %ld-%ld", (long)k->min, (long)k->max);
                return true;
            }
        }
        n.set(k->key, value);
    }
    char why[29] = "";
    const int r = strcmp(k->key, "cow_pool") ? 0 : check(n, d[1 - w], wk->ram, why);   // the pool is RAM
    if (r == 2) { refuse(p, why); return true; }
    p.find_page = page;
    p.find_key = k->key;
    if (!strcmp(d[w].get(k->key), n.get(k->key))) return true;
    p.write = true;
    p.wsec = d[w].sec;
    p.wkey = k->key;
    p.wval = n.get(k->key);
    strcpy(p.msg, r == 1 ? why : "Saved: restart on Config");
    return true;
}

// Is `sec` one of the page's two disks, usable on this board and not in the file?
NOINLINE static bool absent(const char* ini, const char* sec) {
    const std::unique_ptr<Work> wk(work(ini));
    if (!wk) return false;
    const int w = find(wk->d, sec);
    return w >= 0 && wk->d[w].usable && !wk->d[w].there;
}

bool plan_new(const form::Ctx& c, uint8_t act, const char* sec, Plan& p) {
    if (strcasecmp(sec, "pico_rd") && strcasecmp(sec, "ramdisk")) return false;   // a section that is not there has its type's name
    if (!absent(c.ini, sec)) return false;
    return plan_main(c, act, sec, "enabled", "", p);
}

bool plan(const form::Ctx& c, const char* page, uint8_t act, const char* sec, const char* key, const char* value, Plan& p) {
    if (!strcmp(page, PAGE)) return plan_main(c, act, sec, key, value, p);
    return plan_adv(c, page, act, key, value, p);
}

}  // namespace rdpage
