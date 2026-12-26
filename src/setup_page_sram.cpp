// Settings: the SRAM card's rows on its Devices sub-page. See
// setup_page_sram.hpp.
//
// What the rows may promise is what SRamDisk::readConfig does:
//   - allow_boot=false: the card no longer answers the ROM's probe (write
//     0xA5 to the data port, read it back - 9Z-504M E7BA). The probe guards
//     the boot at start AND the monitor's EB / ES commands, so nothing in
//     the ROM reaches the card then: no menu, hence no Settings either.
//     With @menu / @explorer the row refuses "no" (as "Switched on" does
//     for this device); an ini that has it shows it and CR/DEL undo it.
//   - image=@menu / @explorer and in_ram=true: the image is copied to the
//     heap (its length, 128-byte header included) and read_only decides
//     whether the MZ-800 may write it. Served from flash it is read only
//     whatever the ini says.
//   - an image file: read only, served from the file; in_ram is not looked at.
//   - size: only compared and stored; with an image the card is as long as
//     the image (9 + its body). The row shows that and takes no value.
#include "setup_page_sram.hpp"
#include "setup_form_int.hpp"
#include "setup_page_ramdisks.hpp"
#include "ini_catalog.hpp"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <memory>
#include <new>

namespace srpage {

using form::Field;
using form::Plan;
using form::put;
using form::two_col;
using form::refuse;

static const char DEV_PAGE[] = "dev=";        // setup_form.cpp: one device's page
static const char TYPE[] = "sramdisk";
static constexpr unsigned COL = 19;           // the value column of the device's rows
static const char SAVED[] = "Saved: restart on Config";

// A bus handler's stack (docs/design/core-stacks.md) and FatFS runs below
// (the image's f_stat, the RAM disks' in ram_beside_disks): small frames,
// apart, the card on the heap
#define NOINLINE __attribute__((noinline))

enum Kind : uint8_t { IMG_BUILTIN, IMG_FILE };
enum RowKind : uint8_t { R_BOOT, R_RO, R_RAM, R_SIZE, R_COUNT };
static const char* const KEYS[R_COUNT] = { "allow_boot", "read_only", "in_ram", "size" };

struct Card {
    std::string sec;                  // the section as the file spells it
    bool there = false;               // the ini has it
    bool off = false;                 // enabled=false (by hand: the pages do not switch it off)
    std::string val[R_COUNT];         // the four keys as text
    bool set[R_COUNT] = { false, false, false, false };
    std::string image = "@menu";      // sramdisk.cpp's default
    Kind kind = IMG_BUILTIN;
    uint32_t bytes = 0;               // a built-in image's length
    int st = rdpage::ST_MISSING;      // an image file, as the card sees it now
    uint32_t fsize = 0;
    bool ram_known = false;           // has: the heap a RAM copy can have at the next boot
    uint32_t has = 0;
    std::string a, v;                 // the line parser's
    Field row;                        // the row being composed

    // iniparser_getboolean: the first character decides, else the default
    bool flag(RowKind r, bool dflt) const {
        const char c = val[r].empty() ? 0 : val[r][0];
        if (c == 'y' || c == 'Y' || c == '1' || c == 't' || c == 'T') return true;
        if (c == 'n' || c == 'N' || c == '0' || c == 'f' || c == 'F') return false;
        return dflt;
    }
    bool boots() const { return flag(R_BOOT, true); }
    bool ram_key() const { return flag(R_RAM, false); }
    bool ro_key() const { return flag(R_RO, true); }
    // what the card does: a RAM copy only of a built-in image, writable only as a RAM copy
    bool in_ram() const { return kind == IMG_BUILTIN && ram_key(); }
    bool read_only() const { return !in_ram() || ro_key(); }
    uint32_t need() const { return bytes + 8; }           // one malloc
    // the bytes a program on the card can have: the image's body
    uint32_t room() const {
        const uint32_t n = kind == IMG_BUILTIN ? bytes : (kind == IMG_FILE && st == rdpage::ST_FILE) ? fsize : 0;
        return n > 128 ? (n - 128 > 65535 ? 65535 : n - 128) : 0;
    }
    rdpage::Fit fit() const { return ram_known ? rdpage::ram_fit(need(), has) : rdpage::FIT_UNKNOWN; }
};

// Why the row's key does nothing in this configuration; nullptr: it counts
static const char* idle(const Card& k, RowKind r) {
    if (r == R_BOOT) return nullptr;
    if (r == R_SIZE) return "The image sets the size";
    if (r == R_RAM) return k.kind == IMG_FILE ? "Only for @menu and @explorer" : nullptr;
    if (k.kind == IMG_FILE) return "A file image is read only";
    return k.ram_key() ? nullptr : "First: Copy into RAM = yes";
}

NOINLINE static void load(const char* ini, const char* sec, Card& k) {
    k.sec = sec;
    bool in = false;
    for (const char* p = ini; p && *p; ) {
        const char* nl = strchr(p, '\n');
        const char* e = nl ? nl : p + strlen(p);
        const int t = form::ini_line(p, e, k.a, k.v);
        if (t == 1) {
            in = !strcasecmp(k.a.c_str(), sec);
            if (in && !k.there) { k.there = true; k.sec = k.a; }
        } else if (t == 2 && in) {
            if (!strcasecmp(k.a.c_str(), "image")) k.image = k.v;
            if (!strcasecmp(k.a.c_str(), "enabled")) k.off = form::bool_of(k.v.c_str()) == 0;
            for (int r = 0; r < R_COUNT; r++)
                if (!strcasecmp(k.a.c_str(), KEYS[r])) { k.val[r] = k.v; k.set[r] = true; }
        }
        if (!nl) break;
        p = nl + 1;
    }
    if (k.image.empty()) k.image = "@menu";   // "image=": the default too
    k.bytes = sr_image_bytes(k.image.c_str());
    k.kind = k.bytes ? IMG_BUILTIN : IMG_FILE;
}

// The card's side: the image file, the heap for a RAM copy
NOINLINE static void probe(const char* ini, Card& k) {
    if (k.kind == IMG_FILE) k.st = rdpage::rd_stat(k.image.c_str(), &k.fsize);
    if (k.kind != IMG_BUILTIN) return;
    k.ram_known = rdpage::ram_beside_disks(ini, k.has);
}

NOINLINE bool ram_copy(const char* ini, RamCopy& out) {
    out = RamCopy();
    const std::unique_ptr<Card> k(new (std::nothrow) Card);
    if (!k) return false;
    // the first section of the type; not in the file: the type's own name
    std::string& sec = k->sec;
    for (const char* p = ini; p && *p && sec.empty(); ) {
        const char* nl = strchr(p, '\n');
        if (form::ini_line(p, nl ? nl : p + strlen(p), k->a, k->v) == 1 && form::section_type(k->a) == TYPE) sec = k->a;
        p = nl ? nl + 1 : nullptr;
    }
    if (sec.empty()) sec = TYPE;
    put(out.sec, sec.c_str(), sizeof(out.sec) - 1);
    load(ini, out.sec, *k);
    out.held = sr_ram_held(out.sec);
    out.need = k->there && !k->off && k->in_ram() ? k->need() : 0;
    return true;
}

// The caller asks the card next (probe), from its own frame: FatFS runs below
static Card* card(const char* ini, const char* sec) {
    Card* k = new (std::nothrow) Card;
    if (k) load(ini, sec, *k);
    return k;
}

// -------------------- the rows --------------------

NOINLINE static void emit(Card& k, RowKind r, form::Sink sink, void* user) {
    Field& f = k.row;
    memset(&f, 0, sizeof(f));
    put(f.sec, k.sec.c_str(), 31);
    strcpy(f.key, KEYS[r]);
    f.flags = k.set[r] ? form::F_SET : 0;
    const char* why = idle(k, r);
    // A key that does nothing: locked with the reason. One the file has is
    // left open for DEL (CR gets the reason from plan())
    if (why && !k.set[r]) { f.flags |= form::F_LOCK; put(f.edit, why, 63); }
    switch (r) {
    case R_BOOT: {
        const bool on = k.boots();
        f.widget = form::W_TOGGLE;
        f.num = on;
        two_col(f.text, "Boots at start", COL, on ? "yes" : "no");
        if (k.kind != IMG_BUILTIN) {
            strcpy(f.line1, on ? "Off: the ROM skips the card" : "The ROM skips the card");
            strcpy(f.line2, "Applies after a restart");
        } else if (on) {
            f.flags |= form::F_PROT;      // the menu needs it: plan() refuses "no"
            strcpy(f.line1, "Needed for the menu and EB");
            strcpy(f.line2, "Stays on: it starts the menu");
        } else {                          // only a hand-edited ini gets here
            f.flags |= form::F_PROT;
            strcpy(f.line1, "OFF: no menu, no EB!");
            strcpy(f.line2, "CR switches it back on");
        }
        break;
    }
    case R_RO: {
        const bool ro = k.read_only();
        f.widget = form::W_TOGGLE;
        f.num = ro;
        two_col(f.text, "Read only", COL, ro ? "yes" : "no");
        if (why) {
            strcpy(f.line1, k.set[r] ? "In the ini, not used: DEL" : "The MZ-800 cannot change it");
            put(f.line2, why, 28);
        } else if (ro) {
            strcpy(f.line1, "No: programs can write it");
            strcpy(f.line2, "Applies after a restart");
        } else {
            strcpy(f.line1, "Programs can change the card");
            strcpy(f.line2, "Power-on brings the image");
        }
        break;
    }
    case R_RAM: {
        const bool on = k.in_ram();
        f.widget = form::W_TOGGLE;
        f.num = on;
        two_col(f.text, "Copy into RAM", COL, on ? "yes" : "no");
        if (why) {
            strcpy(f.line1, k.set[r] ? "In the ini, not used: DEL" : "The image stays where it is");
            put(f.line2, why, 28);
        } else {
            rdpage::ram_text(k.need(), k.has, k.ram_known, f.line1);
            const rdpage::Fit fit = k.fit();
            strcpy(f.line2, fit == rdpage::FIT_NO ? "It does not fit" : fit == rdpage::FIT_MAYBE ? "It may not fit"
                          : on ? "Applies after a restart" : "For programs that write it");
        }
        break;
    }
    default: {
        char t[12] = "-";
        const uint32_t room = k.room();
        if (room) snprintf(t, sizeof(t), "%lu B", (unsigned long)room);
        f.widget = form::W_NUMBER;
        two_col(f.text, "Size", COL, t);
        if (k.set[r]) {
            put(f.edit, k.val[r].c_str(), 63);
            snprintf(f.line1, sizeof(f.line1), "size=%.10s: not used", k.val[r].c_str());
            strcpy(f.line2, "Not used. DEL takes it out");
        } else {
            strcpy(f.line1, room ? "The image's body, in bytes" : "The image is not there");
            strcpy(f.line2, "Set by the image: fixed");
        }
        break;
    }
    }
    sink(f, user);
}

NOINLINE static void rows(const form::Ctx& c, const char* sec, form::Sink sink, void* user) {
    const std::unique_ptr<Card> k(card(c.ini, sec));
    if (!k || !k->there) return;
    probe(c.ini, *k);
    for (int r = 0; r < R_COUNT; r++) emit(*k, (RowKind)r, sink, user);
}

bool is_page(const char* page) {
    return !strncmp(page, DEV_PAGE, 4) && form::section_type(page + 4) == TYPE;
}

bool is_key(const char* key) {
    for (const char* k : KEYS) if (!strcasecmp(key, k)) return true;
    return false;
}

// The base page's last row, kept until these are out (on the heap: no
// static RAM for a page that is rarely open, nothing on the core 1 stack)
struct Hold { form::Sink sink; void* user; bool held; Field link; };

// The base page's rows pass through; its link to "=<section>" waits
static void hold_sink(const Field& f, void* user) {
    Hold* w = static_cast<Hold*>(user);
    if (f.widget == form::W_LINK && f.key[0] == '=') { w->link = f; w->held = true; return; }
    w->sink(f, w->user);
}

bool build(const form::Ctx& c, const char* page, form::Header& h, form::Sink sink, void* user, Builder base) {
    if (!sink) return base(c, page, h, sink, user);
    const std::unique_ptr<Hold> w(new (std::nothrow) Hold);
    if (!w) return false;
    w->sink = sink; w->user = user; w->held = false;
    if (!base(c, page, h, hold_sink, w.get())) return false;
    if (!w->held) return true;            // not in the ini: its switch only
    rows(c, page + 4, sink, user);
    sink(w->link, user);
    return true;
}

// -------------------- changes --------------------

NOINLINE static bool plan_card(const Card& k, const char* page, uint8_t act, RowKind r, const char* value, Plan& p) {
    const char* why = idle(k, r);
    const char* msg = SAVED;
    std::string v;                        // "" = the key goes: its default applies
    if (r == R_SIZE) {
        if (act != form::ACT_SET && act != form::ACT_DEFAULT) return false;
        if (act == form::ACT_SET && value[0]) { refuse(p, why); return true; }
    } else {
        if (act != form::ACT_NEXT && act != form::ACT_DEFAULT) return false;
        // a key that does nothing can be taken out, not set
        if (why && act == form::ACT_NEXT) { refuse(p, why); return true; }
        if (act == form::ACT_NEXT && r == R_BOOT) {
            if (k.boots()) {
                // the lock-out: without the probe's answer nothing starts the
                // menu, so nothing reaches Settings to undo it (Options can)
                if (k.kind == IMG_BUILTIN) { refuse(p, "Without it: no menu, no EB"); return true; }
                v = "false";
            }
        } else if (act == form::ACT_NEXT && r == R_RO) {
            if (k.ro_key()) v = "false";
        } else if (act == form::ACT_NEXT && !k.ram_key()) {
            const rdpage::Fit fit = k.fit();
            if (fit == rdpage::FIT_NO) { p.code = 1; rdpage::ram_refusal(k.need(), k.has, p.msg); return true; }
            v = "true";
            msg = fit == rdpage::FIT_MAYBE ? "Saved, but it may not fit" : k.ro_key() ? "Saved. Next: Read only = no" : SAVED;
        }
    }
    p.find_page = page;
    p.find_key = KEYS[r];
    if (v.empty() && !k.set[r]) return true;      // as it was: nothing to write, nothing to say
    p.write = true;
    p.wsec = k.sec;
    p.wkey = KEYS[r];
    p.wval = v;
    strcpy(p.msg, msg);
    return true;
}

bool plan(const form::Ctx& c, const char* page, uint8_t act, const char* key, const char* value, Plan& p) {
    int r = 0;
    while (r < R_COUNT && strcasecmp(key, KEYS[r])) r++;
    const IniSection* s = ini_section_find(TYPE);
    if (r == R_COUNT || !s || !ini_section_supported(*s)) return false;
    const std::unique_ptr<Card> k(card(c.ini, page + 4));
    if (!k) return false;
    if (!k->there) { refuse(p, "Switch it on first"); return true; }
    probe(c.ini, *k);
    return plan_card(*k, page, act, (RowKind)r, value, p);
}

void guard_image(const form::Ctx& c, Plan& p) {
    const std::unique_ptr<Card> k(card(c.ini, p.wsec.c_str()));
    if (!k) return;                       // no memory to look: as before this check
    k->image = p.wval.empty() ? "@menu" : p.wval;
    k->bytes = sr_image_bytes(k->image.c_str());
    k->kind = k->bytes ? IMG_BUILTIN : IMG_FILE;
    if (k->kind != IMG_BUILTIN) return;   // a program: the page has said there is no menu then
    if (k->ram_key()) {
        probe(c.ini, *k);
        const rdpage::Fit fit = k->fit();
        if (fit == rdpage::FIT_NO) {
            p.write = false;
            p.code = 1;
            rdpage::ram_refusal(k->need(), k->has, p.msg);
            return;
        }
        if (fit == rdpage::FIT_MAYBE) strcpy(p.msg, "Saved, but it may not fit");
    }
    if (k->boots()) return;
    // allow_boot=false was right for the program; it goes first, so that a
    // failure in between leaves a card that starts something
    p.more.insert(p.more.begin(), { p.wsec, p.wkey, p.wval });
    p.wkey = KEYS[R_BOOT];
    p.wval.clear();
}

}  // namespace srpage
