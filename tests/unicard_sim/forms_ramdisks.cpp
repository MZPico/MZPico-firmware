// The Settings RAM disks page (src/setup_page_ramdisks.cpp, issue #30) per
// board class: run.sh builds this once per class, as forms.cpp. The card
// behind the page (heap, files, free space) is the three rd_* functions
// below, set by each check. The write path through the real unicard.cpp
// (several keys in one SET) is in sim.cpp, section 12j.
#include "setup_form.hpp"
#include "setup_page_ramdisks.hpp"
#include "ini_check.hpp"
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
static uint32_t g_ram;                                   // rd_ram_free
static std::map<std::string, uint32_t> g_files;          // path -> length
static std::map<std::string, uint32_t> g_free;           // "flash" / "sd" -> free KB (absent: no such volume)
namespace rdpage {
uint32_t rd_ram_free(const char*, const char*, const char*) { return g_ram; }
static std::string vol_of(const char* path) { const char* c = strchr(path, ':'); return c ? std::string(path, c - path) : ""; }
int rd_stat(const char* path, uint32_t* size) {
    *size = 0;
    if (!g_free.count(vol_of(path))) return ST_NO_VOLUME;
    const auto it = g_files.find(path);
    if (it == g_files.end()) return ST_MISSING;
    *size = it->second;
    return ST_FILE;
}
bool rd_vol_free_kb(const char* path, uint32_t* kb) {
    const auto it = g_free.find(vol_of(path));
    if (it == g_free.end()) return false;
    *kb = it->second;
    return true;
}
}
// A card: heap for the RAM disks in KB, flash:/ free in KB, sd:/ free in KB (-1: no card)
static void card(uint32_t ram_kb, uint32_t flash_kb = 800, int sd_kb = 4000000) {
    g_ram = ram_kb * 1024;
    g_files.clear();
    g_free.clear();
    g_free["flash"] = flash_kb;
    if (sd_kb >= 0) g_free["sd"] = (uint32_t)sd_kb;
    g_files["flash:/pico_rd.img"] = 65536;                // the default ini's image, as boot creates it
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
static Page page(const std::string& ini, const char* name = "RAMdisk") {
    Page p;
    form::Ctx c{ini.c_str(), nullptr, "test"};
    p.ok = form::build(c, name, p.h, sink, &p);
    return p;
}
// The row `key` of the section's disk
static const form::Field* row(const Page& p, const char* sec, const char* key) {
    for (const auto& f : p.rows) if (!strcmp(f.sec, sec) && !strcmp(f.key, key)) return &f;
    return nullptr;
}
static int row_at(const Page& p, const char* sec, const char* key) {
    for (size_t i = 0; i < p.rows.size(); i++) if (!strcmp(p.rows[i].sec, sec) && !strcmp(p.rows[i].key, key)) return (int)i;
    return -1;
}
static std::string text(const Page& p, const char* sec, const char* key) {
    const form::Field* f = row(p, sec, key);
    return f ? f->text : "(no row)";
}
static std::string fits(const std::string& ini, const char* sec) { return text(page(ini), sec, ""); }
static std::string all(const Page& p) {
    std::string s;
    for (const auto& f : p.rows) s += std::string(f.text) + "\n";
    return s;
}
static void show(const Page& p, const char* name) {
    printf("--- %s: %s ---\n%s\n", FORMS_BOARD, name, p.h.title);
    for (const auto& f : p.rows) printf("%-28s|%c%c%c %-28s| %s\n", f.text, (f.flags & form::F_DIM) ? 'd' : ' ', (f.flags & form::F_LOCK) ? 'L' : ' ',
                                        (f.flags & form::F_SET) ? 's' : ' ', f.line1, f.line2);
}

struct Res { bool ok; form::Plan p; };
static Res set(const std::string& ini, const char* sec, uint8_t act, const char* key, const char* value = "", const char* pg = "RAMdisk") {
    Res r;
    form::Ctx c{ini.c_str(), nullptr, "test"};
    r.ok = form::plan(c, pg, act, sec, key, value, r.p);
    return r;
}
// "key=value key=value" of everything the SET writes, in order ("key=" removes)
static std::string wr(const Res& r) {
    if (!r.ok) return "(no such row)";
    if (r.p.code) return std::string("REFUSED ") + r.p.msg;
    if (!r.p.write) return "(nothing)";
    std::string s = r.p.wkey + "=" + r.p.wval;
    for (const auto& m : r.p.more) s += " " + m.key + "=" + m.val;
    return s;
}
#define WROTE(r, want) CHECK(wr(r) == (want), "%s: '%s' (%s)", #r, wr(r).c_str(), (r).p.msg)

static const char NEXT = form::ACT_NEXT, SET = form::ACT_SET, DEL = form::ACT_DEFAULT;

int main(int argc, char** argv) {
    const bool verbose = argc > 1 && !strcmp(argv[1], "-v");
    const std::string def = DEFAULT_INI;
    const char* SAVED = "Set: save+restart on Exit";

    // ---- the page of the default ini: the PicoRD in its file, the paged disk off
    {
        card(150);
        const Page p = page(def);
        if (verbose) show(p, "RAMdisk (default ini)");
        CHECK(p.ok && (p.h.flags & form::PF_LIST) && !strcmp(p.h.title, "RAM disks (after a restart)"), "header '%s'", p.h.title);
        const std::string want = std::string(
            "MZPico RAM disk    on\n"
            "  Size      64K\n"
            "  Storage   a file\n"
            "  Image     flash:/pico_rd.i\n"
            "  Read only no\n"
            "  Fits?     yes\n") + (DELUXE ? "Paged RAM disk     off\n" : "Paged RAM disk     (Deluxe)\n");
        CHECK(all(p) == want, "default page:\n%s", all(p).c_str());
        const form::Field* f = row(p, "pico_rd", "enabled");
        CHECK(f && f->widget == form::W_TOGGLE && f->num == 1 && !(f->flags & (form::F_DIM | form::F_SET | form::F_LOCK))
              && !strcmp(f->line1, "[pico_rd] 64K, in a file") && !strcmp(f->line2, "Applies after a restart"), "switch row '%s'", f ? f->line1 : "");
        f = row(p, "pico_rd", "size");
        CHECK(f && f->widget == form::W_CHOICE && (f->flags & form::F_SET) && !strcmp(f->line1, "flash:/ the image is there") && !strcmp(f->line2, "CR: the next size"), "size row '%s'", f ? f->line1 : "");
        f = row(p, "pico_rd", "storage");
        CHECK(f && f->widget == form::W_CHOICE && (f->flags & form::F_SET) && !strcmp(f->line1, "Kept in a file. Slower"), "storage row '%s'", f ? f->line1 : "");
        f = row(p, "pico_rd", "image");
        CHECK(f && f->widget == form::W_FILE && f->aux[0] == 0 && !strcmp(f->edit, "flash:/pico_rd.img") && !strcmp(f->line1, "= flash:/pico_rd.img"), "image row '%s'", f ? f->edit : "");
        f = row(p, "pico_rd", "read_only");
        CHECK(f && f->widget == form::W_TOGGLE && f->num == 0 && !(f->flags & form::F_SET), "read only row");
        f = row(p, "pico_rd", "");
        CHECK(f && f->widget == form::W_INFO && !strcmp(f->line1, "RAM: needs 1K, has 150K") && !strcmp(f->line2, "flash:/ the image is there"), "fit row '%s' '%s'", f ? f->line1 : "", f ? f->line2 : "");
        f = row(p, "ramdisk", "enabled");
        if (DELUXE) CHECK(f && (f->flags & form::F_DIM) && !(f->flags & form::F_LOCK) && f->num == 0 && !strcmp(f->line1, "Not in the ini: CR adds it"), "ramdisk: off, one CR away");
        else CHECK(f && (f->flags & form::F_LOCK) && (f->flags & form::F_DIM) && !strcmp(f->edit, "Needs the Deluxe board") && !strcmp(f->line1, "Needs the Deluxe board"), "ramdisk locked on Frugal");
        // the page list: after Sound, before Clock
        uint8_t recs[16 * form::PAGE_SIZE];
        const unsigned n = form::pages(recs, 16);
        int at = -1, clock = -1;
        for (unsigned i = 0; i < n; i++) {
            const char* l = reinterpret_cast<char*>(recs + i * form::PAGE_SIZE + 1);
            if (!strcmp(l, "RAMdisk") && recs[i * form::PAGE_SIZE] == form::K_FORM) at = (int)i;
            if (!strcmp(l, "Clock")) clock = (int)i;
        }
        CHECK(at > 0 && clock == at + 1 && n <= form::MAX_PAGES, "RAMdisk in the page list (%d, Clock %d, %u pages)", at, clock, n);
        CHECK(!page(def, "rdadv=").ok && !page(def, "rdadv=fdc").ok && !page(def, "rdadv=ramdisk").ok, "rdadv= of nothing");
    }

    // ---- every row of both disks, and the cow link
    if (DELUXE) {
        card(150, 800);
        g_files["flash:/POP.IMG"] = 524288;
        const std::string ini = "[sramdisk]\r\n[ramdisk]\r\nsize=131072\r\n[pico_rd]\r\nimage=flash:/POP.IMG\r\nmode=cow\r\nread_only=true\r\n[pico_mgr]\r\n";
        const Page p = page(ini);
        if (verbose) show(p, "RAMdisk (both on, cow)");
        CHECK(all(p) ==
            "MZPico RAM disk    on\n"
            "  Size      512K\n"
            "  Storage   image+RAM (cow)\n"
            "  Image     flash:/POP.IMG\n"
            "  Read only yes\n"
            "  Fits?     no: RAM is short\n"
            "  Advanced...\n"
            "Paged RAM disk     on\n"
            "  Size      128K\n"
            "  Storage   RAM\n"
            "  Read only no\n"
            "  Fits?     no: RAM is short\n", "both disks:\n%s", all(p).c_str());
        const form::Field* f = row(p, "pico_rd", "rdadv=pico_rd");
        CHECK(f && f->widget == form::W_LINK && !strcmp(f->line2, "Pool size, learning"), "the Advanced link");
        // the pool 72K + tables: 76K; each disk has what the other leaves of the 150K
        f = row(p, "pico_rd", "");
        CHECK(f && !strcmp(f->line1, "RAM: needs 76K, has 21K") && !strcmp(f->line2, "flash:/ the image is there"), "cow RAM line '%s'", f ? f->line1 : "");
        f = row(p, "ramdisk", "size");
        CHECK(f && !strcmp(f->line1, "RAM: needs 128K, has 74K") && !strcmp(f->line2, "CR: next size (64K pages)"), "ramdisk size lines '%s'", f ? f->line1 : "");
        f = row(p, "ramdisk", "storage");
        CHECK(f && !(f->flags & form::F_SET) && !strcmp(f->line1, "Fast. Empty after power-off"), "ramdisk storage");
    }

    // ---- on / off
    {
        card(150);
        WROTE(set(def, "pico_rd", NEXT, "enabled"), "enabled=false");
        const std::string off = "[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=65536\r\nenabled=false\r\n[pico_mgr]\r\n";
        WROTE(set(off, "pico_rd", NEXT, "enabled"), "enabled=");
        WROTE(set(off, "pico_rd", DEL, "enabled"), "enabled=");
        WROTE(set("[pico_rd]\r\nenabled=true\r\n", "pico_rd", DEL, "enabled"), "enabled=");
        const Page p = page(off);
        // off: its rows stay (dimmed), so it can be set up before it is switched on
        CHECK(text(p, "pico_rd", "enabled") == "MZPico RAM disk    off" && row(p, "pico_rd", "size") && (row(p, "pico_rd", "size")->flags & form::F_DIM)
              && (row(p, "pico_rd", "enabled")->flags & form::F_SET), "a disk that is off keeps its rows");
        // not in the file: the default ini's PicoRD (a file on flash:/, 64K)
        Res r = set("[pico_mgr]\r\n", "pico_rd", NEXT, "enabled");
        WROTE(r, "enabled=true image=flash:/pico_rd.img");            // the file is there: its 64K
        g_files.clear();
        r = set("[pico_mgr]\r\n", "pico_rd", NEXT, "enabled");
        WROTE(r, "enabled=true image=flash:/pico_rd.img size=64K");   // to be created: it needs a size
        CHECK(!strcmp(r.p.msg, SAVED) && r.p.row == 0, "new PicoRD: '%s' row %u", r.p.msg, r.p.row);
        CHECK(wr(set("[pico_mgr]\r\n", "pico_rd", NEXT, "size")) == "(no such row)", "a disk that is not there has one row");
        // flash:/ full: in RAM if that fits
        card(150, 10);
        g_files.clear();
        WROTE(set("[pico_mgr]\r\n", "pico_rd", NEXT, "enabled"), "enabled=true");
        card(40, 10);
        g_files.clear();
        WROTE(set("[pico_mgr]\r\n", "pico_rd", NEXT, "enabled"), "REFUSED Needs 64K of RAM, has 40K");
        // the port rule of the Devices page
        card(150);
        WROTE(set("[fdc]\r\nbase_port=0x40\r\n[pico_rd]\r\nenabled=false\r\n", "pico_rd", NEXT, "enabled"), "REFUSED Port 45 is used by fdc");
        WROTE(set("[fdc]\r\nbase_port=0x40\r\n", "pico_rd", NEXT, "enabled"), "REFUSED Port 45 is used by fdc");
        // Devices -> "Switched on" for a disk that is not in the file makes
        // the same change (form::plan hands it to this page), and answers
        // for the Devices page's row
        card(150);
        g_files.clear();
        r = set("[pico_mgr]\r\n", "pico_rd", NEXT, "enabled", "", "dev=pico_rd");
        WROTE(r, "enabled=true image=flash:/pico_rd.img size=64K");
        CHECK(!strcmp(r.p.msg, SAVED) && r.p.find_page == "dev=pico_rd" && r.p.find_key == "enabled", "Devices adds the PicoRD as this page does: '%s' -> %s", r.p.msg, r.p.find_page.c_str());
        card(40, 10);
        g_files.clear();
        WROTE(set("[pico_mgr]\r\n", "pico_rd", NEXT, "enabled", "", "dev=pico_rd"), "REFUSED Needs 64K of RAM, has 40K");
        card(150);
        WROTE(set("[fdc]\r\nbase_port=0x40\r\n", "pico_rd", NEXT, "enabled", "", "dev=pico_rd"), "REFUSED Port 45 is used by fdc");
        // a disk that is in the file stays the Devices page's own: one key
        WROTE(set("[pico_rd]\r\nsize=128K\r\nenabled=false\r\n", "pico_rd", NEXT, "enabled", "", "dev=pico_rd"), "enabled=");
        if (DELUXE) {
            card(70);
            WROTE(set(def, "ramdisk", NEXT, "enabled", "", "dev=ramdisk"), "enabled=true image=flash:/ramdisk.img");
        } else CHECK(!set(def, "ramdisk", NEXT, "enabled", "", "dev=ramdisk").ok, "Devices: no paged disk on Frugal");
        // switching on what does not fit is refused; its rows are there to change it first
        card(150);
        const std::string big = "[pico_rd]\r\nsize=128K\r\nenabled=false\r\n";
        card(100);
        WROTE(set(big, "pico_rd", NEXT, "enabled"), "REFUSED Needs 128K of RAM, has 100K");
        CHECK(fits(big, "pico_rd") == "  Fits?     no: RAM is short", "an off disk shows what switching on would meet: '%s'", fits(big, "pico_rd").c_str());
        WROTE(set(big, "pico_rd", NEXT, "size"), "size=64K");        // a disk that is off takes any change
        WROTE(set(big, "pico_rd", NEXT, "read_only"), "read_only=true");
        if (DELUXE) {
            card(150);
            r = set(def, "ramdisk", NEXT, "enabled");
            WROTE(r, "enabled=true");                       // in RAM, 64K: the MZ-1R18 as it was
            const Page d = page(def);
            CHECK(r.p.row == row_at(d, "ramdisk", "enabled") && r.p.row == 6, "the paged disk's switch is row %u", r.p.row);
            card(70);                                       // not surely in RAM: a file
            WROTE(set(def, "ramdisk", NEXT, "enabled"), "enabled=true image=flash:/ramdisk.img");   // one page: no size needed
            card(70, 30);                                   // nor on flash:/
            WROTE(set(def, "ramdisk", NEXT, "enabled"), "REFUSED flash:/ needs 64K, has 14K");
            card(150);
            WROTE(set("[fdc]\r\nbase_port=0xE4\r\n", "ramdisk", NEXT, "enabled"), "REFUSED Port E9 is used by fdc");
            // ramdisk2 is not this page's: the first section of a type is
            const Page two = page("[ramdisk]\r\nsize=128K\r\n[ramdisk2]\r\nbase_port=0xA0\r\nsize=1M\r\n");
            CHECK(text(two, "ramdisk", "size") == "  Size      128K" && !row(two, "ramdisk2", "size"), "the first ramdisk section");
        } else {
            CHECK(wr(set(def, "ramdisk", NEXT, "enabled")) == "(no such row)" && wr(set("[ramdisk]\r\n", "ramdisk", NEXT, "size")) == "(no such row)", "no paged disk on Frugal");
            const Page fr = page("[ramdisk]\r\nsize=128K\r\n");
            CHECK(text(fr, "ramdisk", "enabled") == "Paged RAM disk     (Deluxe)" && !row(fr, "ramdisk", "size"), "Frugal: one locked row even with a section");
        }
    }

    // ---- sizes
    {
        const std::string f64 = def;
        card(150, 2000);
        WROTE(set(f64, "pico_rd", NEXT, "size"), "size=128K");
        const char* const step[5] = { "64K", "128K", "256K", "512K", "1M" };
        for (int i = 0; i < 5; i++) {
            const std::string ini = std::string("[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=") + step[i] + "\r\n";
            const Res r = set(ini, "pico_rd", NEXT, "size");
            CHECK(wr(r) == std::string("size=") + step[(i + 1) % 5] && r.p.row == 1, "a file: after %s comes '%s'", step[i], wr(r).c_str());
            CHECK(text(page(ini), "pico_rd", "size") == std::string("  Size      ") + step[i], "size shown as %s", step[i]);
        }
        // a volume that holds 512K but not 1M: the round goes on at 64K
        card(150, 600);
        WROTE(set("[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=512K\r\n", "pico_rd", NEXT, "size"), "size=64K");
        CHECK(text(page("[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=512K\r\n"), "pico_rd", "") == "  Fits?     yes", "512K fits 600K free (64K are there)");
        CHECK(fits("[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=1M\r\n", "pico_rd") == "  Fits?     no: flash:/ full", "1M does not: '%s'", fits("[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=1M\r\n", "pico_rd").c_str());
        {
            const Page p = page("[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=1M\r\n");
            const form::Field* f = row(p, "pico_rd", "");
            CHECK(f && !strcmp(f->line2, "flash:/ needs 960K, has 584K"), "disk line '%s'", f ? f->line2 : "");
        }
        card(150, 460);       // 448K more for 512K: only without the 16K kept for saving settings
        CHECK(fits("[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=512K\r\n", "pico_rd") == "  Fits?     no: flash:/ full", "a volume without room for the reserve");
        Res r = set("[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=256K\r\n", "pico_rd", NEXT, "size");
        WROTE(r, "size=64K");  // 512K and 1M are skipped
        card(150, 464);       // the same with exactly the reserve left
        WROTE(set("[pico_rd]\r\nimage=flash:/pico_rd.img\r\nsize=256K\r\n", "pico_rd", NEXT, "size"), "size=512K");
        // two images still to be made share what is free
        if (DELUXE) {
            card(150, 600);
            g_files.clear();
            const char* two = "[pico_rd]\r\nimage=flash:/a.img\r\nsize=%s\r\n[ramdisk]\r\nimage=flash:/b.img\r\nsize=256K\r\n";
            char ini[160];
            snprintf(ini, sizeof(ini), two, "256K");
            CHECK(fits(ini, "pico_rd") == "  Fits?     yes" && fits(ini, "ramdisk") == "  Fits?     yes", "256K + 256K in 600K");
            snprintf(ini, sizeof(ini), two, "512K");
            CHECK(fits(ini, "pico_rd") == "  Fits?     no: flash:/ full" && fits(ini, "ramdisk") == "  Fits?     no: flash:/ full", "512K + 256K in 600K: each would fit alone");
            card(150, 600);
        }
        // in RAM: 64K and 128K, and only what fits
        card(210);
        WROTE(set("[pico_rd]\r\n", "pico_rd", NEXT, "size"), "size=128K");
        WROTE(set("[pico_rd]\r\nsize=128K\r\n", "pico_rd", NEXT, "size"), "size=64K");
        card(100);
        WROTE(set("[pico_rd]\r\n", "pico_rd", NEXT, "size"), "REFUSED Needs 128K of RAM, has 100K");
        card(132);            // 128K + 4K: fits on paper only
        r = set("[pico_rd]\r\n", "pico_rd", NEXT, "size");
        WROTE(r, "size=128K");
        CHECK(!strcmp(r.p.msg, "Set, but it may not fit"), "RAM within the margin: '%s'", r.p.msg);
        // other values of the file are shown and left alone; the round starts above them
        card(150, 2000);
        CHECK(text(page("[pico_rd]\r\nsize=100000\r\n"), "pico_rd", "size") == "  Size      100000", "an odd size");
        CHECK(text(page("[pico_rd]\r\nsize=0x30000\r\nimage=sd:/a.img\r\n"), "pico_rd", "size") == "  Size      192K", "hex");
        WROTE(set("[pico_rd]\r\nsize=0x30000\r\nimage=sd:/a.img\r\n", "pico_rd", NEXT, "size"), "size=256K");
        WROTE(set(def, "pico_rd", DEL, "size"), "size=");
        WROTE(set(def, "pico_rd", SET, "size", "512k"), "size=512K");
        WROTE(set(def, "pico_rd", SET, "size", "big"), "REFUSED A size: 64K, 512K, 1M...");
        // no size and an image that is not there yet: the PicoRD has no size
        g_files.clear();
        CHECK(text(page("[pico_rd]\r\nimage=flash:/new.img\r\n"), "pico_rd", "size") == "  Size      not set"
              && fits("[pico_rd]\r\nimage=flash:/new.img\r\n", "pico_rd") == "  Fits?     no: see below", "a PicoRD without a size");
        if (DELUXE) {
            // the paged disk: whole 64K pages
            CHECK(text(page("[ramdisk]\r\nsize=100000\r\n"), "ramdisk", "size") == "  Size      128K", "the paged disk rounds up");
            const form::Field* f = row(page("[ramdisk]\r\n"), "ramdisk", "size");
            CHECK(f && !strcmp(f->text, "  Size      64K") && !(f->flags & form::F_SET) && !strcmp(f->line2, "CR: next. Paging needs 128K+"), "one page: '%s'", f ? f->line2 : "");
        }
    }

    // ---- where it is kept
    {
        card(150, 2000);
        Res r = set("[pico_rd]\r\n", "pico_rd", NEXT, "storage");
        WROTE(r, "image=flash:/pico_rd.img");                       // the file is there: its 64K
        CHECK(r.p.row == 2 && !strcmp(r.p.msg, SAVED), "storage row %u", r.p.row);
        g_files.clear();
        WROTE(set("[pico_rd]\r\n", "pico_rd", NEXT, "storage"), "image=flash:/pico_rd.img size=64K");   // to be created: it needs a size
        WROTE(set("[pico_rd]\r\nsize=256K\r\n", "pico_rd", NEXT, "storage"), "image=flash:/pico_rd.img");
        // a file -> image+RAM: a flash:/ image stays, another moves to flash:/
        WROTE(set(def, "pico_rd", NEXT, "storage"), "mode=cow");
        WROTE(set("[pico_rd]\r\nimage=sd:/rd.img\r\nsize=512K\r\n", "pico_rd", NEXT, "storage"), "image=flash:/pico_rd.img mode=cow");
        // image+RAM -> RAM: both keys go; a size only flash could hold shrinks
        WROTE(set("[pico_rd]\r\nimage=flash:/a.img\r\nmode=cow\r\nsize=64K\r\n", "pico_rd", NEXT, "storage"), "image= mode=");
        r = set("[pico_rd]\r\nimage=flash:/a.img\r\nmode=cow\r\nsize=512K\r\n", "pico_rd", NEXT, "storage");
        WROTE(r, "image= mode= size=64K");
        CHECK(!strcmp(r.p.msg, "Set: 64K is what RAM holds"), "said: '%s'", r.p.msg);
        // no RAM for 64K at all: the round skips RAM
        card(40, 2000);
        WROTE(set("[pico_rd]\r\nimage=flash:/a.img\r\nmode=cow\r\ncow_pool=8\r\nsize=512K\r\n", "pico_rd", NEXT, "storage"), "mode=");
        // DEL: back to RAM (the default), if it fits
        WROTE(set(def, "pico_rd", DEL, "storage"), "REFUSED Needs 64K of RAM, has 40K");
        card(150, 2000);
        WROTE(set(def, "pico_rd", DEL, "storage"), "image=");
        // the pool must fit as well
        card(60, 2000);
        r = set(def, "pico_rd", NEXT, "storage");
        WROTE(r, "image=");                                         // no room for the pool: on to RAM, which is tight
        CHECK(!strcmp(r.p.msg, "Set, but it may not fit"), "said: '%s'", r.p.msg);
        card(40, 2000);
        WROTE(set(def, "pico_rd", NEXT, "storage"), "REFUSED Needs 74K of RAM, has 40K");
        // a full flash:/: no new image there
        card(150, 30);
        g_files.clear();
        WROTE(set("[pico_rd]\r\n", "pico_rd", NEXT, "storage"), "REFUSED flash:/ needs 64K, has 14K");
        if (DELUXE) {
            // the card has one cow disk
            card(200, 2000);
            const std::string two = "[pico_rd]\r\nimage=flash:/a.img\r\nmode=cow\r\n[ramdisk]\r\nimage=flash:/ramdisk.img\r\nsize=64K\r\n";
            WROTE(set(two, "ramdisk", NEXT, "storage"), "image=");          // cow is taken: on to RAM
            const std::string both = "[pico_rd]\r\nimage=flash:/a.img\r\nmode=cow\r\n[ramdisk]\r\nimage=flash:/b.img\r\nmode=cow\r\n";
            CHECK(fits(both, "ramdisk") == "  Fits?     no: see below" && !strcmp(row(page(both), "ramdisk", "")->line2, "Only one image+RAM disk")
                  && fits(both, "pico_rd") != "  Fits?     no: see below", "two cow disks: the second in the file is skipped");
            WROTE(set("[pico_rd]\r\nimage=flash:/a.img\r\nmode=cow\r\n[ramdisk]\r\nimage=flash:/b.img\r\nmode=cow\r\nenabled=false\r\n", "ramdisk", NEXT, "enabled"), "REFUSED Only one image+RAM disk");
            WROTE(set("[ramdisk]\r\n", "ramdisk", NEXT, "storage"), "image=flash:/ramdisk.img");
        }
    }

    // ---- the image (the picker's answer)
    {
        card(150, 2000);
        g_files["flash:/POP800RD.IMG"] = 524288;
        g_files["sd:/odd.bin"] = 100000;
        Res r = set(def, "pico_rd", SET, "image", "flash:/POP800RD.IMG");
        WROTE(r, "image=flash:/POP800RD.IMG size=512K");               // an image brings its size
        CHECK(!strcmp(r.p.msg, "Set: size is the image's") && r.p.row == 3, "said '%s', row %u", r.p.msg, r.p.row);
        WROTE(set(def, "pico_rd", SET, "image", "sd:/odd.bin"), "image=sd:/odd.bin size=100000");
        WROTE(set(def, "pico_rd", SET, "image", "sd:/new.img"), "image=sd:/new.img");   // typed with F2: created at boot, 64K
        WROTE(set("[pico_rd]\r\nimage=flash:/pico_rd.img\r\n", "pico_rd", SET, "image", "sd:/new.img"), "image=sd:/new.img size=64K");
        r = set(def, "pico_rd", SET, "image", "");
        WROTE(r, "image=");                                            // DEL in the picker: in RAM
        CHECK(r.p.row == 2, "the cursor goes to Storage (%u)", r.p.row);
        WROTE(set(def, "pico_rd", DEL, "image"), "image=");
        r = set("[pico_rd]\r\nimage=flash:/POP800RD.IMG\r\nsize=512K\r\n", "pico_rd", SET, "image", "");
        WROTE(r, "image= size=64K");
        CHECK(!strcmp(r.p.msg, "Set: 64K is what RAM holds"), "no image, and 512K is no size for RAM: '%s'", r.p.msg);
        const std::string cow = "[pico_rd]\r\nimage=flash:/a.img\r\nmode=cow\r\n";
        WROTE(set(cow, "pico_rd", SET, "image", "sd:/odd.bin"), "REFUSED The image must be on flash:/");
        WROTE(set(cow, "pico_rd", SET, "image", "flash:/POP800RD.IMG"), "image=flash:/POP800RD.IMG size=512K");
        // the recipe: PicoRD, image+RAM over POP800RD.IMG, three CRs from the default
        card(150, 2000, -1);
        g_files["flash:/POP800RD.IMG"] = 524288;
        WROTE(set(def, "pico_rd", SET, "image", "sd:/x.img"), "REFUSED sd:/ is not there (no card)");
        CHECK(fits("[pico_rd]\r\nimage=sd:/x.img\r\nsize=64K\r\n", "pico_rd") == "  Fits?     no: see below", "no SD card");
        if (DELUXE) {
            g_files["flash:/odd"] = 100000;
            WROTE(set("[ramdisk]\r\nimage=flash:/x.img\r\n", "ramdisk", SET, "image", "flash:/odd"), "image=flash:/odd size=128K");   // whole pages
        }
    }

    // ---- write protect
    {
        card(150);
        Res r = set(def, "pico_rd", NEXT, "read_only");
        WROTE(r, "read_only=true");
        CHECK(r.p.row == 4, "read only row %u", r.p.row);
        WROTE(set("[pico_rd]\r\nread_only=true\r\n", "pico_rd", NEXT, "read_only"), "read_only=");
        WROTE(set("[pico_rd]\r\nread_only=yes\r\n", "pico_rd", DEL, "read_only"), "read_only=");
        // a disk that does not fit as it is: this row is not what is wrong
        card(20);
        WROTE(set("[pico_rd]\r\nsize=128K\r\n", "pico_rd", NEXT, "read_only"), "read_only=true");
        CHECK(wr(set(def, "pico_rd", NEXT, "cow_pool")) == "(no such row)" && wr(set(def, "fdc", NEXT, "enabled")) == "(no such row)", "the page's own rows only");
    }

    // ---- the cow details
    {
        card(150, 2000);
        g_files["flash:/POP.IMG"] = 524288;
        const std::string cow = "[pico_rd]\r\nimage=flash:/POP.IMG\r\nmode=cow\r\n[pico_mgr]\r\n";
        const Page a = page(cow, "rdadv=pico_rd");
        if (verbose) show(a, "rdadv=pico_rd");
        CHECK(a.ok && (a.h.flags & form::PF_LIST) && !strcmp(a.h.title, "[pico_rd] image+RAM (cow)"), "adv header '%s'", a.h.title);
        CHECK(all(a) ==
            "Pool, KB       72\n"
            "Learning       auto\n"
            "Learned after  2\n"
            "Stop after     0\n"
            "Fits in RAM?   yes\n"
            "All its settings...\n", "adv rows:\n%s", all(a).c_str());
        if (a.rows.size() == 6) {
            CHECK(a.rows[0].widget == form::W_NUMBER && !strcmp(a.rows[0].key, "cow_pool") && !strcmp(a.rows[0].edit, "72") && (a.rows[0].flags & form::F_DIM)
                  && !strcmp(a.rows[0].line1, "RAM for changes, KB (1-255)"), "pool row");
            CHECK(a.rows[1].widget == form::W_CHOICE && !strcmp(a.rows[1].line1, "On for images the card made"), "learn row '%s'", a.rows[1].line1);
            CHECK(a.rows[4].widget == form::W_INFO && !strcmp(a.rows[4].line1, "RAM: needs 76K, has 150K"), "adv RAM line '%s'", a.rows[4].line1);
            CHECK(a.rows[5].widget == form::W_LINK && !strcmp(a.rows[5].key, "=pico_rd"), "adv link '%s'", a.rows[5].key);
        }
        Res r = set(cow, "", SET, "cow_pool", "100", "rdadv=pico_rd");
        WROTE(r, "cow_pool=100");
        CHECK(r.p.find_page == "rdadv=pico_rd" && r.p.find_key == "cow_pool" && !strcmp(r.p.msg, SAVED), "adv: where the row is");
        WROTE(set(cow, "", SET, "cow_pool", "300", "rdadv=pico_rd"), "REFUSED Range 1-255");
        WROTE(set(cow, "", SET, "cow_pool", "200", "rdadv=pico_rd"), "REFUSED Needs 205K of RAM, has 150K");
        r = set(cow, "", SET, "cow_pool", "140", "rdadv=pico_rd");
        WROTE(r, "cow_pool=140");
        CHECK(!strcmp(r.p.msg, "Set, but it may not fit"), "a pool at the limit: '%s'", r.p.msg);
        WROTE(set("[pico_rd]\r\nimage=flash:/POP.IMG\r\nmode=cow\r\ncow_pool=100\r\n", "", DEL, "cow_pool", "", "rdadv=pico_rd"), "cow_pool=");
        WROTE(set(cow, "", NEXT, "learn", "", "rdadv=pico_rd"), "learn=true");
        WROTE(set("[pico_rd]\r\nmode=cow\r\nimage=flash:/POP.IMG\r\nlearn=frozen\r\n", "", NEXT, "learn", "", "rdadv=pico_rd"), "learn=");   // auto: the key goes
        WROTE(set(cow, "", SET, "learn_converge", "3", "rdadv=pico_rd"), "learn_converge=3");
        WROTE(set(cow, "", SET, "learn_freeze_after", "2000", "rdadv=pico_rd"), "REFUSED Range 0-1000");
        CHECK(wr(set(cow, "", SET, "image", "x", "rdadv=pico_rd")) == "(no such row)" && wr(set(cow, "", SET, "cow_pool", "9", "rdadv=fdc")) == "(no such row)", "adv: its four keys");
        const Page s = page("[pico_rd]\r\nmode=cow\r\nimage=flash:/POP.IMG\r\nlearn=false\r\ncow_pool=16\r\n", "rdadv=pico_rd");
        CHECK(s.rows.size() == 6 && !strcmp(s.rows[0].text, "Pool, KB       16") && (s.rows[0].flags & form::F_SET) && !strcmp(s.rows[1].text, "Learning       false")
              && !strcmp(s.rows[1].line1, "The image stays as it is"), "adv: set values");
        CHECK(page("[ramdisk]\r\nmode=cow\r\nimage=flash:/POP.IMG\r\n", "rdadv=ramdisk").ok == DELUXE, "rdadv=ramdisk on Deluxe only");
        // a prepared image that is not there, and nothing may create it
        const std::string gone = "[pico_rd]\r\nmode=cow\r\nimage=flash:/gone.img\r\nlearn=false\r\n";
        CHECK(fits(gone, "pico_rd") == "  Fits?     no: see below" && !strcmp(row(page(gone), "pico_rd", "")->line2, "No image and learning is off"), "cow without its image");
        // an unrelated row of a disk that does not fit is still editable; the pool is not
        card(30, 2000);
        g_files["flash:/POP.IMG"] = 524288;
        WROTE(set(cow, "", SET, "learn_converge", "5", "rdadv=pico_rd"), "learn_converge=5");
        WROTE(set(cow, "", SET, "cow_pool", "64", "rdadv=pico_rd"), "REFUSED Needs 68K of RAM, has 30K");
        WROTE(set(cow, "", SET, "cow_pool", "8", "rdadv=pico_rd"), "cow_pool=8");
        WROTE(set(cow, "", SET, "cow_pool", "0x10", "rdadv=pico_rd"), "cow_pool=0x10");
        WROTE(set(cow, "", SET, "cow_pool", "12k", "rdadv=pico_rd"), "REFUSED Range 1-255");
        WROTE(set(cow, "", DEL, "learn", "", "rdadv=pico_rd"), "(nothing)");
    }

    // ---- the estimate itself
    {
        using namespace rdpage;
        CHECK(ram_need(0, 65536, 72) == 65544 && ram_need(0, 131072, 72) == 131080, "a disk in RAM: its size");
        CHECK(ram_need(1, 1048576, 72) == 1024, "a file: about 1K whatever the size");
        // CowStore::ramBytes for 512K/72: 72*1030 + 1024*2 + 512 + 444 = 77164, + the object
        CHECK(ram_need(2, 524288, 72) == 72 * 1030 + 2048 + 512 + 1024 && ram_need(2, 1048576, 72) == 72 * 1030 + 4096 + 1024 + 1024, "cow: pool + tables (%u)", ram_need(2, 524288, 72));
        CHECK(ram_fit(65544, 65544 + RAM_MARGIN) == FIT_YES && ram_fit(65544, 65544 + RAM_MARGIN - 1) == FIT_MAYBE && ram_fit(65544, 65544 - RAM_MARGIN) == FIT_MAYBE
              && ram_fit(65544, 65544 - RAM_MARGIN - 1) == FIT_NO, "the margin, both ways");
        CHECK(ram_fit(1024, 0) == FIT_YES, "a file source is below what the estimate can tell");
        // typical heaps for the RAM disks (free + their own share), KB: what the page says
        struct { const char* board; uint32_t ram; const char* ram64; const char* ram128; const char* cow512; const char* cow1m; } H[] = {
            { "Frugal 2M",          190, "yes", "yes",              "yes", "yes" },
            { "Deluxe 2M",          165, "yes", "yes",              "yes", "yes" },
            { "Frugal 2M W / 16M",  130, "yes", "maybe not",        "yes", "yes" },
            { "Deluxe 2M W",        105, "yes", "no: RAM is short", "yes", "yes" },
            { "Deluxe 16M W",        70, "maybe not", "no: RAM is short", "maybe not", "no: RAM is short" },
            { "less",                50, "no: RAM is short", "no: RAM is short", "no: RAM is short", "no: RAM is short" },
        };
        for (const auto& h : H) {
            card(h.ram, 2000);
            g_files["flash:/a.img"] = 1048576;
            const std::string f = "  Fits?     ";
            CHECK(fits("[pico_rd]\r\nsize=64K\r\n", "pico_rd") == f + h.ram64, "%s: 64K in RAM '%s'", h.board, fits("[pico_rd]\r\nsize=64K\r\n", "pico_rd").c_str());
            CHECK(fits("[pico_rd]\r\nsize=128K\r\n", "pico_rd") == f + h.ram128, "%s: 128K in RAM '%s'", h.board, fits("[pico_rd]\r\nsize=128K\r\n", "pico_rd").c_str());
            CHECK(fits("[pico_rd]\r\nimage=flash:/a.img\r\nmode=cow\r\nsize=512K\r\n", "pico_rd") == f + h.cow512, "%s: cow 512K '%s'", h.board, fits("[pico_rd]\r\nimage=flash:/a.img\r\nmode=cow\r\nsize=512K\r\n", "pico_rd").c_str());
            CHECK(fits("[pico_rd]\r\nimage=flash:/a.img\r\nmode=cow\r\n", "pico_rd") == f + h.cow1m, "%s: cow 1M '%s'", h.board, fits("[pico_rd]\r\nimage=flash:/a.img\r\nmode=cow\r\n", "pico_rd").c_str());
            CHECK(fits("[pico_rd]\r\nimage=flash:/a.img\r\n", "pico_rd") == f + "yes", "%s: a file always fits RAM", h.board);
        }
        // a 1M image on the flash of a 2M board (1152K, a little taken): new, it needs it all
        card(150, 1100);
        g_files.clear();
        CHECK(fits("[pico_rd]\r\nimage=flash:/big.img\r\nmode=cow\r\nsize=1M\r\n", "pico_rd") == "  Fits?     yes", "1M on an empty 2M flash");
        card(150, 1030);
        g_files.clear();
        CHECK(fits("[pico_rd]\r\nimage=flash:/big.img\r\nmode=cow\r\nsize=1M\r\n", "pico_rd") == "  Fits?     no: flash:/ full", "1M with 6K to spare");
        card(150, 1000);
        g_files.clear();
        CHECK(fits("[pico_rd]\r\nimage=flash:/big.img\r\nmode=cow\r\nsize=1M\r\n", "pico_rd") == "  Fits?     no: flash:/ full", "1M into 1000K");
        // the heap is not known (0): nothing is refused for RAM, and the page says so
        card(0);
        CHECK(fits("[pico_rd]\r\nsize=128K\r\n", "pico_rd") == "  Fits?     not known" && !strcmp(row(page("[pico_rd]\r\nsize=128K\r\n"), "pico_rd", "")->line1, "RAM: needs 128K"), "unknown heap");
        WROTE(set("[pico_rd]\r\n", "pico_rd", NEXT, "size"), "size=128K");
    }

    // ---- one RAM verdict: "Fits?" and the ini check (INICHECK), over a
    // matrix of disks and heaps - and a static model that would say "no"
    {
        static const char* const KIND[] = { nullptr, "size=64K\r\n", "size=128K\r\n", "size=1M\r\n",
            "image=flash:/pico_rd.img\r\nsize=64K\r\n", "image=flash:/pico_rd.img\r\nmode=cow\r\n",
            "image=flash:/pico_rd.img\r\nmode=cow\r\ncow_pool=20\r\n", "size=128K\r\nenabled=no\r\n" };
        int no = 0, maybe = 0, yes = 0;
        for (int swap = 0; swap < 2; swap++)
        for (const char* a : KIND) for (const char* b : KIND) {
            if (a && b && strstr(a, "cow") && strstr(b, "cow")) continue;   // the second one is refused as such (INICHK_COW)
            if (!DELUXE && b) continue;
            for (uint32_t kb : { 10, 60, 66, 70, 76, 100, 130, 140, 170, 210, 260 }) {
                card(kb);
                const std::string sa = a ? std::string("[pico_rd]\r\n") + a : "", sb = b ? std::string("[ramdisk]\r\n") + b : "";
                std::string ini = "[sramdisk]\r\n[pico_mgr]\r\n" + (swap ? sb + sa : sa + sb);
                const Page p = page(ini);
                IniCheckEnv e;
                e.deluxe = DELUXE;
                e.heap_total = 20 * 1024;                // the model must not be asked about these two
                e.ndisk = (uint8_t)rdpage::ram_verdicts(ini.c_str(), 0, e.disk);
                std::vector<char> t(ini.begin(), ini.end()); t.push_back(0);
                IniCheckRecord rec[INI_CHECK_MAX_RECORDS];
                int bad; bool lng;
                const int n = ini_check(t.data(), ini.size(), e, rec, INI_CHECK_MAX_RECORDS, &bad, &lng);
                for (const char* sec : { "pico_rd", "ramdisk" }) {
                    const char* k = *sec == 'p' ? a : b;
                    if (!k || strstr(k, "enabled=no")) continue;
                    const std::string fit = text(p, sec, "");
                    const IniCheckRecord* r = nullptr;
                    for (int i = 0; i < n; i++) if (rec[i].code == INICHK_RAM && !strcmp(rec[i].section, sec)) r = &rec[i];
                    const std::string says = !r ? "yes" : strstr(r->line2, "may be") ? "maybe not" : "no: RAM is short";
                    CHECK(fit == "  Fits?     " + says, "%uK, %s[%s]: the page '%s', the check '%s'", kb, ini.c_str(), sec, fit.c_str(), r ? r->line2 : "(no record)");
                    !r ? yes++ : says[0] == 'm' ? maybe++ : no++;
                }
            }
        }
        CHECK(yes > 20 && maybe > 4 && no > 20, "the matrix has every verdict (%d yes, %d maybe, %d no)", yes, maybe, no);
        // the texts: beside the other disk, and at all
        if (DELUXE) {
            card(150);
            std::string ini = "[sramdisk]\n[pico_mgr]\n[pico_rd]\nsize=128K\n[ramdisk]\nsize=64K\n";
            IniCheckEnv e; e.deluxe = true;
            e.ndisk = (uint8_t)rdpage::ram_verdicts(ini.c_str(), 0, e.disk);
            std::vector<char> t(ini.begin(), ini.end()); t.push_back(0);
            IniCheckRecord rec[4]; int bad; bool lng;
            const int n = ini_check(t.data(), ini.size(), e, rec, 4, &bad, &lng);
            CHECK(n == 2 && !strcmp(rec[0].line1, "Needs 128 KB, 85 KB free") && !strcmp(rec[0].line2, "not with the other RAM disk") && !strcmp(rec[1].section, "ramdisk"), "two that do not fit together (%d '%s')", n, n > 0 ? rec[0].line1 : "");
        }
    }

    printf("forms_ramdisks [%s]: %d checks, %d failures\n", FORMS_BOARD, checks, fails);
    return fails ? 1 : 0;
}
