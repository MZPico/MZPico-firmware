// The SRAM card's rows on its Devices sub-page (src/setup_page_sram.cpp,
// issue #43) per board class: run.sh builds this once per class, as
// forms.cpp. The card behind the rows (heap, the image file, the built-in
// images' lengths, the RAM copy the running card holds) is the rd_* and
// sr_* functions below, set by each check. The write path through the real
// unicard.cpp is in sim.cpp, section 12k.
#include "setup_form.hpp"
#include "setup_page_ramdisks.hpp"
#include "setup_page_sram.hpp"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

static const char DEFAULT_INI[] =
#include "forms_default_ini.inc"

#ifdef BOARD_DELUXE
static const bool DELUXE = true;
#else
static const bool DELUXE = false;
#endif

// ---- the card ----
static const uint32_t MENU = 12042, EXPLORER = 23029;    // the built-in MZFs of v0.7.0, header included
static uint32_t g_ram, g_held;
static std::map<std::string, uint32_t> g_files;          // path -> length
namespace rdpage {
uint32_t rd_ram_free(const char*, const char*, const char*) { return g_ram; }
int rd_stat(const char* path, uint32_t* size) {
    *size = 0;
    if (strncmp(path, "sd:", 3) && strncmp(path, "flash:", 6)) return ST_NO_VOLUME;
    const auto it = g_files.find(path);
    if (it == g_files.end()) return ST_MISSING;
    *size = it->second;
    return ST_FILE;
}
bool rd_vol_free_kb(const char*, uint32_t* kb) { *kb = 4000; return true; }
}
namespace srpage {
uint32_t sr_image_bytes(const char* image) { return !strcmp(image, "@menu") ? MENU : !strcmp(image, "@explorer") ? EXPLORER : 0; }
uint32_t sr_ram_held(const char*) { return g_held; }
}
// A card: the heap the RAM disks page measures, in bytes; what the running SRAM card holds
static void card(uint32_t ram, uint32_t held = 0) {
    g_ram = ram;
    g_held = held;
    g_files.clear();
    g_files["flash:/pico_rd.img"] = 65536;
}

static int checks, fails;
static void check(bool ok, const char* fmt, ...) {
    checks++;
    if (ok) return;
    fails++;
    va_list ap;
    va_start(ap, fmt);
    printf("FAIL [%s] ", FORMS_BOARD);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}
#define CHECK(c, ...) check((c), __VA_ARGS__)

struct Page { bool ok; form::Header h; std::vector<form::Field> rows; };
static void sink(const form::Field& f, void* user) { static_cast<Page*>(user)->rows.push_back(f); }
static Page page(const std::string& ini, const char* name = "dev=sramdisk") {
    Page p;
    form::Ctx c{ini.c_str(), nullptr, "test"};
    p.ok = form::build(c, name, p.h, sink, &p);
    return p;
}
static const form::Field* row(const Page& p, const char* key) {
    for (const auto& f : p.rows) if (!strcmp(f.key, key)) return &f;
    return nullptr;
}
static std::string all(const Page& p) {
    std::string s;
    for (const auto& f : p.rows) s += std::string(f.text) + "\n";
    return s;
}
// "text|flags|line1|line2" of a row: L locked, s set
static std::string R(const Page& p, const char* key) {
    const form::Field* f = row(p, key);
    if (!f) return "(no row)";
    return std::string(f->text) + "|" + ((f->flags & form::F_LOCK) ? "L" : "") + ((f->flags & form::F_SET) ? "s" : "") + "|" + f->line1 + "|" + f->line2;
}
static void show(const Page& p, const char* name) {
    printf("--- %s: %s ---\n%s\n", FORMS_BOARD, name, p.h.title);
    for (const auto& f : p.rows) printf("%-28s|%c%c %-28s| %-28s| %s\n", f.text, (f.flags & form::F_LOCK) ? 'L' : ' ', (f.flags & form::F_SET) ? 's' : ' ', f.line1, f.line2, f.edit);
}

struct Res { bool ok; form::Plan p; };
static Res set(const std::string& ini, uint8_t act, const char* key, const char* value = "", const char* pg = "dev=sramdisk") {
    Res r;
    form::Ctx c{ini.c_str(), nullptr, "test"};
    r.ok = form::plan(c, pg, act, "", key, value, r.p);
    return r;
}
// "key=value" of what the SET writes ("key=" removes), then the message
static std::string wr(const Res& r) {
    if (!r.ok) return "(no such row)";
    if (r.p.code) return std::string("REFUSED ") + r.p.msg;
    if (!r.p.write) return "(nothing)";
    return r.p.wsec + ":" + r.p.wkey + "=" + r.p.wval + " / " + r.p.msg;
}
#define WROTE(r, want) CHECK(wr(r) == (want), "%s: '%s'", #r, wr(r).c_str())
#define ROW(p, key, want) CHECK(R(p, key) == (want), "row %s: '%s'", key, R(p, key).c_str())

static const char NEXT = form::ACT_NEXT, SET = form::ACT_SET, DEL = form::ACT_DEFAULT;

int main(int argc, char** argv) {
    const bool verbose = argc > 1 && !strcmp(argv[1], "-v");
    const std::string def = DEFAULT_INI;
    const std::string S = "sramdisk:";
    const std::string SAVED = " / Saved: restart on Config";

    // ---- the sub-page of the default ini: the three rows it had, the four new ones before the link
    {
        card(150 * 1024);
        const Page p = page(def);
        if (verbose) show(p, "dev=sramdisk (default ini)");
        CHECK(p.ok && (p.h.flags & form::PF_LIST) && !strcmp(p.h.title, "[sramdisk] SRAM card (boot)"), "header '%s'", p.h.title);
        CHECK(all(p) ==
            "Switched on        yes\n"
            "Base port          0xF8\n"
            "Boots at start     yes\n"
            "Read only          yes\n"
            "Copy into RAM      no\n"
            "Size               11914 B\n"
            "All its settings...\n", "default page:\n%s", all(p).c_str());
        // the rows it had, as they were
        const form::Field* f = &p.rows[0];
        CHECK(f->widget == form::W_TOGGLE && f->num == 1 && f->flags == form::F_PROT && !strcmp(f->key, "enabled") && !strcmp(f->sec, "sramdisk") && !strcmp(f->line2, "Applies after a restart"), "Switched on, unchanged");
        f = &p.rows[1];
        CHECK(f->widget == form::W_PORT && !strcmp(f->key, "base_port") && !strcmp(f->edit, "0xF8") && !strcmp(f->line1, "Ports F8-FA"), "Base port, unchanged ('%s')", f->line1);
        f = &p.rows[6];
        CHECK(f->widget == form::W_LINK && !strcmp(f->key, "=sramdisk") && !strcmp(f->line2, "As on the Options page"), "the link, last");
        // the new ones
        ROW(p, "allow_boot", "Boots at start     yes||Needed for the menu and EB|Stays on: it starts the menu");
        ROW(p, "read_only", "Read only          yes|L|The MZ-800 cannot change it|First: Copy into RAM = yes");
        ROW(p, "in_ram", "Copy into RAM      no||RAM: needs 12K, has 149K|For programs that write it");
        ROW(p, "size", "Size               11914 B|L|The image's body, in bytes|Set by the image: fixed");
        f = row(p, "allow_boot");
        CHECK(f->widget == form::W_TOGGLE && f->num == 1 && (f->flags & form::F_PROT) && !(f->flags & form::F_LOCK) && !strcmp(f->sec, "sramdisk"), "allow_boot: a toggle, on, protected");
        f = row(p, "read_only");
        CHECK(f->widget == form::W_TOGGLE && f->num == 1 && !strcmp(f->edit, "First: Copy into RAM = yes"), "read_only: locked, why ('%s')", f->edit);
        f = row(p, "in_ram");
        CHECK(f->widget == form::W_TOGGLE && f->num == 0, "in_ram: a toggle, off");
        f = row(p, "size");
        CHECK(f->widget == form::W_NUMBER && !strcmp(f->edit, "The image sets the size"), "size: locked, why ('%s')", f->edit);
        // FIELD's row numbers and the row a SET returns to
        form::Ctx c{def.c_str(), nullptr, "test"};
        CHECK(form::find_row(c, "dev=sramdisk", "enabled") == 0 && form::find_row(c, "dev=sramdisk", "base_port") == 1 && form::find_row(c, "dev=sramdisk", "allow_boot") == 2
              && form::find_row(c, "dev=sramdisk", "read_only") == 3 && form::find_row(c, "dev=sramdisk", "in_ram") == 4 && form::find_row(c, "dev=sramdisk", "size") == 5, "find_row");
        // header only (no sink)
        form::Header h;
        CHECK(form::build(c, "dev=sramdisk", h, nullptr, nullptr) && !strcmp(h.title, "[sramdisk] SRAM card (boot)"), "header without rows");
    }

    // ---- the other devices' pages have no such rows, and take no such keys
    {
        card(150 * 1024);
        const Page p = page(def, "dev=fdc");
        CHECK(p.ok && p.rows.size() == 3 && !row(p, "in_ram") && !row(p, "allow_boot"), "dev=fdc: three rows (%zu)", p.rows.size());
        const Page q = page(def, "dev=pico_rd");
        CHECK(q.ok && q.rows.size() == 3 && !row(q, "size"), "dev=pico_rd: three rows (%zu)", q.rows.size());
        CHECK(!set(def, NEXT, "in_ram", "", "dev=fdc").ok && !set(def, NEXT, "allow_boot", "", "dev=pico_mgr").ok && !set(def, NEXT, "read_only", "", "dev=pico_rd").ok, "no SRAM keys on other devices' pages");
        CHECK(!set(def, NEXT, "image").ok && !set(def, SET, "in_ram", "true").ok && !set(def, NEXT, "size").ok && !set(def, form::ACT_PROBE, "in_ram").ok, "acts the rows do not have");
        // the rows it had still go to setup_form.cpp
        WROTE(set(def, NEXT, "enabled"), "REFUSED Needed for the menu");
        WROTE(set(def, SET, "base_port", "0xA8"), "REFUSED The ROM boots it only at F8");
    }

    // ---- not in the ini: its switch and port only
    {
        card(150 * 1024);
        const std::string ini = "[pico_mgr]\r\n[fdc]\r\n";
        const Page p = page(ini);
        CHECK(p.ok && p.rows.size() == 2 && !row(p, "allow_boot"), "no section: two rows (%zu)", p.rows.size());
        WROTE(set(ini, NEXT, "allow_boot"), "REFUSED Switch it on first");
        WROTE(set(ini, NEXT, "in_ram"), "REFUSED Switch it on first");
    }

    // ---- Boots at start
    {
        card(150 * 1024);
        WROTE(set(def, NEXT, "allow_boot"), "REFUSED Without it: no menu, no EB");
        WROTE(set(def, DEL, "allow_boot"), "(nothing)");
        const std::string off = "[sramdisk]\r\nallow_boot=false\r\n[pico_mgr]\r\n";
        const Page p = page(off);
        ROW(p, "allow_boot", "Boots at start     no|s|OFF: no menu, no EB!|CR switches it back on");
        CHECK(row(p, "allow_boot")->num == 0, "allow_boot off: num");
        WROTE(set(off, NEXT, "allow_boot"), S + "allow_boot=" + SAVED);
        WROTE(set(off, DEL, "allow_boot"), S + "allow_boot=" + SAVED);
        // as iniparser reads booleans: the first character, else the default
        CHECK(row(page("[sramdisk]\r\nallow_boot=No\r\n"), "allow_boot")->num == 0 && row(page("[sramdisk]\r\nallow_boot=0\r\n"), "allow_boot")->num == 0
              && row(page("[sramdisk]\r\nallow_boot=off\r\n"), "allow_boot")->num == 1 && row(page("[sramdisk]\r\nallow_boot=TRUE\r\n"), "allow_boot")->num == 1, "allow_boot as boot reads it");
        // "off" is not off for iniparser: the row says yes, and it stays
        WROTE(set("[sramdisk]\r\nallow_boot=off\r\n", NEXT, "allow_boot"), "REFUSED Without it: no menu, no EB");
        WROTE(set("[sramdisk]\r\nallow_boot=off\r\n", DEL, "allow_boot"), S + "allow_boot=" + SAVED);
        // @explorer starts the explorer: refused too. A program of the user's: no menu to lose
        const std::string ex = "[sramdisk]\r\nimage=@explorer\r\n";
        ROW(page(ex), "allow_boot", "Boots at start     yes||Needed for the menu and EB|Stays on: it starts the menu");
        WROTE(set(ex, NEXT, "allow_boot"), "REFUSED Without it: no menu, no EB");
        const std::string file = "[sramdisk]\r\nimage=sd:/game.mzf\r\n";
        g_files["sd:/game.mzf"] = 128 + 20000;
        ROW(page(file), "allow_boot", "Boots at start     yes||Off: the ROM skips the card|Applies after a restart");
        WROTE(set(file, NEXT, "allow_boot"), S + "allow_boot=false" + SAVED);
        ROW(page(file + "allow_boot=false\r\n"), "allow_boot", "Boots at start     no|s|The ROM skips the card|Applies after a restart");
    }

    // ---- Copy into RAM: the cost, the fit, what it unlocks
    {
        card(150 * 1024);
        WROTE(set(def, NEXT, "in_ram"), S + "in_ram=true / Saved. Next: Read only = no");
        WROTE(set(def, DEL, "in_ram"), "(nothing)");
        const std::string ram = "[sramdisk]\r\nin_ram=true\r\n[pico_mgr]\r\n";
        Page p = page(ram);
        if (verbose) show(p, "in_ram=true");
        ROW(p, "in_ram", "Copy into RAM      yes|s|RAM: needs 12K, has 150K|Applies after a restart");
        ROW(p, "read_only", "Read only          yes||No: programs can write it|Applies after a restart");
        CHECK(row(p, "in_ram")->num == 1 && !(row(p, "read_only")->flags & form::F_LOCK), "in_ram on: read_only is free");
        WROTE(set(ram, NEXT, "in_ram"), S + "in_ram=" + SAVED);
        WROTE(set(ram, DEL, "in_ram"), S + "in_ram=" + SAVED);
        // with read_only=false already there: nothing more to do
        WROTE(set("[sramdisk]\r\nread_only=false\r\n", NEXT, "in_ram"), S + "in_ram=true" + SAVED);
        // @explorer is longer
        p = page("[sramdisk]\r\nimage=@explorer\r\nin_ram=true\r\n");
        ROW(p, "in_ram", "Copy into RAM      yes|s|RAM: needs 22K, has 150K|Applies after a restart");
        ROW(p, "size", "Size               22901 B|L|The image's body, in bytes|Set by the image: fixed");

        // the heap: plenty, close, short (RAM_MARGIN = 8K either way of need = 12050)
        const uint32_t need = MENU + 8;
        const struct { uint32_t ram; const char* line2; const char* set; } H[] = {
            { 150 * 1024, "For programs that write it", "sramdisk:in_ram=true / Saved. Next: Read only = no" },
            { need + 8192, "For programs that write it", "sramdisk:in_ram=true / Saved. Next: Read only = no" },
            { need + 8191, "It may not fit", "sramdisk:in_ram=true / Saved, but it may not fit" },
            { need, "It may not fit", "sramdisk:in_ram=true / Saved, but it may not fit" },
            { need - 8192, "It may not fit", "sramdisk:in_ram=true / Saved, but it may not fit" },
            { need - 8193, "It does not fit", "REFUSED Needs 12K of RAM, has 3K" },
            { 1, "It does not fit", "REFUSED Needs 12K of RAM, has 0K" },
        };
        for (const auto& h : H) {
            card(h.ram);
            const std::string ini = "[sramdisk]\r\n[pico_mgr]\r\n";       // no RAM disk: the heap is all its
            const Page q = page(ini);
            CHECK(!strcmp(row(q, "in_ram")->line2, h.line2), "heap %lu: '%s'", (unsigned long)h.ram, row(q, "in_ram")->line2);
            WROTE(set(ini, NEXT, "in_ram"), h.set);
        }
        // @explorer is 22K
        card(28 * 1024);
        const std::string ex = "[sramdisk]\r\nimage=@explorer\r\n";
        ROW(page(ex), "in_ram", "Copy into RAM      no||RAM: needs 22K, has 28K|It may not fit");
        WROTE(set(ex, NEXT, "in_ram"), S + "in_ram=true / Saved, but it may not fit");
        card(12 * 1024);
        ROW(page(ex), "in_ram", "Copy into RAM      no||RAM: needs 22K, has 12K|It does not fit");
        WROTE(set(ex, NEXT, "in_ram"), "REFUSED Needs 22K of RAM, has 12K");
        // the RAM disks that are on take theirs first; one that is off does not
        const std::string disk = "[sramdisk]\r\n[pico_rd]\r\nsize=64K\r\n";
        card(60 * 1024);
        ROW(page(disk), "in_ram", "Copy into RAM      no||RAM: needs 12K, has 0K|It does not fit");
        WROTE(set(disk, NEXT, "in_ram"), "REFUSED Needs 12K of RAM, has 0K");
        card(80 * 1024);
        ROW(page(disk), "in_ram", "Copy into RAM      no||RAM: needs 12K, has 15K|It may not fit");
        ROW(page(disk + "enabled=false\r\n"), "in_ram", "Copy into RAM      no||RAM: needs 12K, has 80K|For programs that write it");
        WROTE(set(disk + "enabled=false\r\n", NEXT, "in_ram"), S + "in_ram=true / Saved. Next: Read only = no");
        // a copy that no longer fits says so; switching it off and DEL are never refused
        card(2 * 1024);
        ROW(page(ex + "in_ram=true\r\n"), "in_ram", "Copy into RAM      yes|s|RAM: needs 22K, has 2K|It does not fit");
        WROTE(set(ex + "in_ram=true\r\n", NEXT, "in_ram"), S + "in_ram=" + SAVED);
        WROTE(set(ex + "in_ram=true\r\n", DEL, "in_ram"), S + "in_ram=" + SAVED);
        // the copy the running card holds is free again at the next boot
        card(2 * 1024, EXPLORER + 8);
        ROW(page(ex + "in_ram=true\r\n"), "in_ram", "Copy into RAM      yes|s|RAM: needs 22K, has 24K|It may not fit");
        card(40 * 1024, EXPLORER + 8);
        ROW(page(ex + "in_ram=true\r\n"), "in_ram", "Copy into RAM      yes|s|RAM: needs 22K, has 62K|Applies after a restart");
        // the heap is not known: nothing is refused, the row says what it takes
        card(0);
        ROW(page(ex), "in_ram", "Copy into RAM      no||RAM: needs 22K|For programs that write it");
        WROTE(set(ex, NEXT, "in_ram"), S + "in_ram=true / Saved. Next: Read only = no");
    }

    // ---- Read only: counts for a RAM copy only
    {
        card(150 * 1024);
        const std::string ram = "[sramdisk]\r\nin_ram=true\r\n";
        WROTE(set(ram, NEXT, "read_only"), S + "read_only=false" + SAVED);
        WROTE(set(ram, DEL, "read_only"), "(nothing)");
        const std::string rw = ram + "read_only=false\r\n";
        const Page p = page(rw);
        if (verbose) show(p, "in_ram=true read_only=false");
        ROW(p, "read_only", "Read only          no|s|Programs can change the card|Power-on brings the image");
        CHECK(row(p, "read_only")->num == 0, "read_only off: num");
        WROTE(set(rw, NEXT, "read_only"), S + "read_only=" + SAVED);
        WROTE(set(rw, DEL, "read_only"), S + "read_only=" + SAVED);
        // served from flash it is read only whatever the ini says: CR says why, DEL takes the key out
        WROTE(set(def, NEXT, "read_only"), "REFUSED First: Copy into RAM = yes");
        const std::string idle = "[sramdisk]\r\nread_only=false\r\n";
        ROW(page(idle), "read_only", "Read only          yes|s|In the ini, not used: DEL|First: Copy into RAM = yes");
        WROTE(set(idle, NEXT, "read_only"), "REFUSED First: Copy into RAM = yes");
        WROTE(set(idle, DEL, "read_only"), S + "read_only=" + SAVED);
    }

    // ---- an image file: read only, never in RAM, as long as the file
    {
        card(150 * 1024);
        g_files["sd:/game.mzf"] = 128 + 20000;
        const std::string file = "[sramdisk]\r\nimage=sd:/game.mzf\r\n";
        Page p = page(file);
        if (verbose) show(p, "image=sd:/game.mzf");
        ROW(p, "read_only", "Read only          yes|L|The MZ-800 cannot change it|A file image is read only");
        ROW(p, "in_ram", "Copy into RAM      no|L|The image stays where it is|Only for @menu and @explorer");
        ROW(p, "size", "Size               20000 B|L|The image's body, in bytes|Set by the image: fixed");
        CHECK(!strcmp(row(p, "in_ram")->edit, "Only for @menu and @explorer") && !strcmp(row(p, "read_only")->edit, "A file image is read only"), "the locks say why");
        WROTE(set(file, NEXT, "in_ram"), "REFUSED Only for @menu and @explorer");
        WROTE(set(file, NEXT, "read_only"), "REFUSED A file image is read only");
        // keys the file has anyway: shown as what the card does, DEL removes them
        const std::string both = file + "in_ram=true\r\nread_only=false\r\n";
        p = page(both);
        ROW(p, "in_ram", "Copy into RAM      no|s|In the ini, not used: DEL|Only for @menu and @explorer");
        ROW(p, "read_only", "Read only          yes|s|In the ini, not used: DEL|A file image is read only");
        WROTE(set(both, NEXT, "in_ram"), "REFUSED Only for @menu and @explorer");
        WROTE(set(both, DEL, "in_ram"), S + "in_ram=" + SAVED);
        WROTE(set(both, DEL, "read_only"), S + "read_only=" + SAVED);
        // the firmware knows the two names exactly: "@Menu" is a file name to it
        ROW(page("[sramdisk]\r\nimage=@Menu\r\n"), "in_ram", "Copy into RAM      no|L|The image stays where it is|Only for @menu and @explorer");
        // a file that is not there, a card that is not there
        ROW(page("[sramdisk]\r\nimage=sd:/none.mzf\r\n"), "size", "Size               -|L|The image is not there|Set by the image: fixed");
        ROW(page("[sramdisk]\r\nimage=cloud:/x.mzf\r\n"), "size", "Size               -|L|The image is not there|Set by the image: fixed");
        // image= with nothing after it: no image at all
        p = page("[sramdisk]\r\nimage=\r\n");
        ROW(p, "in_ram", "Copy into RAM      no|L|The image stays where it is|The card has no image");
        ROW(p, "read_only", "Read only          yes|L|The MZ-800 cannot change it|The card has no image");
        ROW(p, "size", "Size               -|L|The card has no image|Set by the image: fixed");
    }

    // ---- Size: the firmware takes it from the image; a key in the file can only go
    {
        card(150 * 1024);
        WROTE(set(def, SET, "size", "32768"), "REFUSED The image sets the size");
        WROTE(set(def, SET, "size", ""), "(nothing)");
        WROTE(set(def, DEL, "size"), "(nothing)");
        const std::string sz = "[sramdisk]\r\nsize=32768\r\nin_ram=true\r\nread_only=false\r\n";
        const Page p = page(sz);
        ROW(p, "size", "Size               11914 B|s|size=32768: not used|Not used. DEL takes it out");
        CHECK(!strcmp(row(p, "size")->edit, "32768"), "size: the editor starts with the file's value");
        WROTE(set(sz, SET, "size", "65535"), "REFUSED The image sets the size");
        WROTE(set(sz, SET, "size", ""), S + "size=" + SAVED);
        WROTE(set(sz, DEL, "size"), S + "size=" + SAVED);
        // and it does not change what a RAM copy takes
        ROW(p, "in_ram", "Copy into RAM      yes|s|RAM: needs 12K, has 150K|Applies after a restart");
    }

    // ---- the section as the file spells it; a second SRAM card
    {
        card(150 * 1024);
        const std::string ini = "[SRamDisk]\r\nIn_Ram = yes\r\n[sramdisk2]\r\nallow_boot=false\r\n";
        ROW(page(ini, "dev=sramdisk"), "in_ram", "Copy into RAM      yes|s|RAM: needs 12K, has 150K|Applies after a restart");
        WROTE(set(ini, NEXT, "in_ram"), "SRamDisk:in_ram=" + SAVED);
        ROW(page(ini, "dev=sramdisk2"), "allow_boot", "Boots at start     no|s|OFF: no menu, no EB!|CR switches it back on");
        WROTE(set(ini, NEXT, "allow_boot", "", "dev=sramdisk2"), "sramdisk2:allow_boot=" + SAVED);
        // a section twice: the last value counts, as for iniparser
        ROW(page("[sramdisk]\r\nin_ram=true\r\n[fdc]\r\n[sramdisk]\r\nin_ram=false\r\n"), "in_ram", "Copy into RAM      no|s|RAM: needs 12K, has 150K|For programs that write it");
    }

    printf("forms_sram [%s]: %d checks, %d failures\n", FORMS_BOARD, checks, fails);
    return fails ? 1 : 0;
}
