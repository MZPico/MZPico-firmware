// Settings forms: see setup_form.hpp. Everything here works on text the
// caller read (the ini, the CARDINFO record), so the unicard host harness
// runs it unchanged. The texts and layouts are the ones the Z80 setup
// program composed itself up to v0.7.0 - the pages must look the same.
#include "setup_form.hpp"
#include "setup_form_int.hpp"
#include "ini_catalog.hpp"
#include "setup_picker.hpp"
#include "dev_ports.hpp"
#include "setup_page_drives.hpp"
#include "setup_page_ramdisks.hpp"
#include "setup_page_config.hpp"
#include "setup_page_update.hpp"
#include "setup_page_receive.hpp"
#include "setup_page_menu.hpp"
#include "setup_page_sram.hpp"
#include "wifi_secret.hpp"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <vector>

namespace form {

static constexpr unsigned L_ROWS = 14;     // rows of a list page
static constexpr unsigned MAX_SECS = 24;   // sections a list shows
static constexpr unsigned MAX_KEYS = 28;   // keys of one section
static constexpr unsigned MSG_Y = 20;      // the message row: nothing is laid out past it

// -------------------- the ini as iniparser reads it --------------------

static void trim(const char*& b, const char*& e) {
    while (b < e && (*b == ' ' || *b == '\t')) b++;
    while (e > b && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) e--;
}

std::string lower(std::string v) {
    for (auto& c : v) c = (char)tolower((unsigned char)c);
    return v;
}

std::string section_type(const std::string& name) {
    size_t n = name.size();
    while (n && name[n - 1] >= '0' && name[n - 1] <= '9') n--;
    return lower(name.substr(0, n));
}

// ";"/"#" comments, [section] (blanks trimmed), key = value with a "..."
// or '...' value (backslash escapes) or a bare one cut at ';'/'#'
int ini_line(const char* b, const char* e, std::string& a, std::string& v) {
    trim(b, e);
    if (b == e || *b == ';' || *b == '#') return 0;
    if (*b == '[') {
        const char* c = static_cast<const char*>(memchr(b, ']', e - b));
        if (!c) return 0;
        const char* nb = b + 1;
        trim(nb, c);
        a.assign(nb, c - nb);
        return 1;
    }
    const char* eq = static_cast<const char*>(memchr(b, '=', e - b));
    if (!eq) return 0;
    const char* kb = b; const char* ke = eq;
    trim(kb, ke);
    if (kb == ke) return 0;
    a.assign(kb, ke - kb);
    const char* vb = eq + 1; const char* ve = e;
    trim(vb, ve);
    v.clear();
    if (vb < ve && (*vb == '"' || *vb == '\'')) {
        const char q = *vb++;
        bool esc = false;
        for (; vb < ve; vb++) {
            if (!esc && *vb == '\\') { esc = true; continue; }
            if (!esc && *vb == q) break;
            v += *vb;
            esc = false;
        }
    } else {
        const char* c = vb;
        while (c < ve && *c != ';' && *c != '#') c++;
        trim(vb, c);
        v.assign(vb, c - vb);
    }
    return 2;
}

bool ini_value(const char* ini, const char* sec, const char* key, std::string& v) {
    std::string a, t;
    bool in = false, found = false;
    for (const char* p = ini; *p; ) {
        const char* nl = strchr(p, '\n');
        const int k = ini_line(p, nl ? nl : p + strlen(p), a, t);
        if (k == 1) in = !strcasecmp(a.c_str(), sec);
        else if (k == 2 && in && !strcasecmp(a.c_str(), key)) { v.swap(t); found = true; }
        if (!nl) break;
        p = nl + 1;
    }
    if (!found) v.clear();
    return found;
}

struct Sec { std::string name, type; uint8_t flags; };   // flags: 1 known type, 2 usable on this board, 4 enabled=false
struct KV { std::string k, v; };

// The sections of the ini (a repeated one once), and with `want` the keys
// of that section (the last definition of each, as iniparser keeps)
static void scan(const char* ini, std::vector<Sec>* secs, const char* want, std::vector<KV>* keys) {
    std::string a, v;
    int sec_row = -1;
    bool in_want = false;
    if (!ini) return;
    for (const char* p = ini; *p; ) {
        const char* nl = strchr(p, '\n');
        const char* e = nl ? nl : p + strlen(p);
        const int t = ini_line(p, e, a, v);
        if (t == 1) {
            in_want = want && !strcasecmp(a.c_str(), want);
            if (secs) {
                sec_row = -1;
                for (size_t i = 0; i < secs->size(); i++)
                    if (!strcasecmp((*secs)[i].name.c_str(), a.c_str())) { sec_row = (int)i; break; }
                if (sec_row < 0) {
                    const std::string ty = section_type(a);
                    const IniSection* s = ini_section_find(ty.c_str());
                    uint8_t f = 0;
                    if (s) { f |= 1; if (ini_section_supported(*s)) f |= 2; }
                    secs->push_back({a, ty, f});
                    sec_row = (int)secs->size() - 1;
                }
            }
        } else if (t == 2) {
            if (secs && sec_row >= 0 && !strcasecmp(a.c_str(), "enabled")) {
                // as iniparser_getboolean(..., true) reads it at boot
                const char c0 = v.empty() ? 0 : v[0];
                const bool off = c0 == 'n' || c0 == 'N' || c0 == '0' || c0 == 'f' || c0 == 'F';
                if (off) (*secs)[sec_row].flags |= 4; else (*secs)[sec_row].flags &= (uint8_t)~4;
            }
            if (keys && in_want) {
                size_t i = 0;
                for (; i < keys->size(); i++) if (!strcasecmp((*keys)[i].k.c_str(), a.c_str())) break;
                if (i < keys->size()) (*keys)[i].v = v;
                else keys->push_back({a, v});
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
}

static void sections(const char* ini, std::vector<Sec>& out) {
    scan(ini, &out, nullptr, nullptr);
    if (out.size() > MAX_SECS) out.resize(MAX_SECS);
}

// -------------------- small text helpers --------------------

void put(char* d, const char* s, size_t n) {   // d holds n + 1
    strncpy(d, s, n);
    d[n] = 0;
}

// "name" padded to w (cut to w - 1: a gap always separates it), then t
void two_col(char* o, const char* a, unsigned w, const char* t) {
    unsigned i = 0;
    while (*a && i + 1 < w) o[i++] = *a++;
    while (i < w) o[i++] = ' ';
    strncpy(o + w, t, PAGE_W - w);
    o[PAGE_W] = 0;
}

static Field g_field;     // the row being composed, of every page (one context: core 1)

Field& blank(uint8_t widget) {
    memset(&g_field, 0, sizeof(g_field));
    g_field.widget = widget;
    return g_field;
}

// A text row: `label` in the label colour, the value after it
static void info(Sink sink, void* user, uint8_t y, const char* label, const char* value) {
    Field& f = blank(W_INFO);
    f.y = y;
    f.num = (uint8_t)strlen(label);
    snprintf(f.text, sizeof(f.text), "%s%s", label, value);
    sink(f, user);
}

// -------------------- numbers and booleans as the firmware reads them --------------------

// strtoul/strtol base 0: "0x" hex, a leading 0 octal, else decimal; no
// sign, the whole text, at most 32 bits
static bool parse_num(const char* s, uint32_t& out) {
    uint32_t v = 0, d;
    unsigned base = 10;
    bool any = false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
    else if (s[0] == '0' && s[1]) { base = 8; s++; }
    for (char c; (c = *s++) != 0; ) {
        c = (char)tolower((unsigned char)c);
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else return false;
        if (d >= base) return false;
        if (v > (0xFFFFFFFFUL - d) / base) return false;
        v = v * base + d;
        any = true;
    }
    out = v;
    return any;
}

// iniparser_getboolean: only the first character counts; 2 = neither
int bool_of(const char* v) {
    const char c = v[0];
    if (c == 'y' || c == 'Y' || c == '1' || c == 't' || c == 'T') return 1;
    if (c == 'n' || c == 'N' || c == '0' || c == 'f' || c == 'F') return 0;
    return 2;
}

// A sound level (iniparser_getint = strtol base 0), clamped to 0..100
static uint8_t level_of(const char* s) {
    const long v = strtol(s, nullptr, 0);
    return v < 0 ? 0 : v > 100 ? 100 : (uint8_t)v;
}

// Next choice after cur in "a|b|c" (case-insensitive, wraps)
static std::string next_choice(const char* choices, const char* cur) {
    const size_t cl = strlen(cur);
    bool take = false;
    for (const char* p = choices; ; ) {
        const char* e = strchr(p, '|');
        const size_t n = e ? (size_t)(e - p) : strlen(p);
        if (take) return std::string(p, n);
        if (cl == n && !strncasecmp(p, cur, n)) take = true;
        if (!e) break;
        p = e + 1;
    }
    const char* e = strchr(choices, '|');
    return std::string(choices, e ? (size_t)(e - choices) : strlen(choices));
}

// [pico_mgr] serves the menu itself and [sramdisk] boots @menu: neither
// may go or be switched off from Settings
static bool menu_section(const std::string& type) {
    return type == "pico_mgr" || type == "sramdisk";
}

// -------------------- "=<section>": the keys of a section --------------------

struct Ent {
    const IniKey* cat;        // nullptr: a key the catalog does not know
    std::string key, value;
    bool set, cut;
};

// The catalog keys of the section's type, then the file's values; keys the
// catalog does not know are added raw
static void entries(const char* ini, const std::string& sec, std::vector<Ent>& out) {
    const std::string type = section_type(sec);
    const IniKey* k;
    for (int i = 0; (k = ini_key_for(type.c_str(), i)) != nullptr && out.size() < MAX_KEYS; i++)
        out.push_back({k, k->key, "", false, false});
    std::vector<KV> kv;
    scan(ini, nullptr, sec.c_str(), &kv);
    for (const KV& e : kv) {
        // [cloud] wifi_password and wifi_password_enc are one row, the
        // wifi_password one, and what is stored is never shown
        // (wifi_secret.hpp): set = "********", and a new one can be typed.
        // Every board: an ini with a password may sit in a card without WiFi
        // [cloud] web_password_enc (web_auth.hpp) is nobody's to read or edit
        // here: it is set from a browser, with the code of the Receive page
        if (!strcasecmp(sec.c_str(), "cloud") && !strcasecmp(e.k.c_str(), "web_password_enc")) continue;
        if (wifi_secret::is_key(sec.c_str(), e.k.c_str())) {
            if (e.v.empty()) continue;
            for (Ent& o : out) if (!strcasecmp(o.key.c_str(), wifi_secret::KEY_PLAIN)) { o.value = wifi_secret::MASK; o.set = true; }
            continue;
        }
        const std::string name = e.k.substr(0, 31);
        size_t i = 0;
        for (; i < out.size(); i++) if (!strcasecmp(out[i].key.c_str(), name.c_str())) break;
        if (i == out.size()) {
            if (out.size() == MAX_KEYS) continue;
            out.push_back({nullptr, name, "", false, false});
        }
        // too long for the editor (it would write the cut text back)
        out[i].cut = e.k.size() > 31 || e.v.size() > 63;
        out[i].value = e.v.substr(0, 63);
        out[i].set = true;
    }
}

static const char* dflt_of(const Ent& e) { return e.cat ? e.cat->dflt : ""; }

static bool bool_now(const Ent& e) {
    int b = e.set ? bool_of(e.value.c_str()) : 2;
    if (b == 2) b = bool_of(dflt_of(e));
    return b == 1;
}

static uint8_t widget_of(const Ent& e) {
    if (!e.cat) return W_TEXT;
    switch (e.cat->type) {
    case INI_BOOL:   return W_TOGGLE;
    case INI_CHOICE: return W_CHOICE;
    case INI_INT:    return W_NUMBER;
    case INI_PORT:   return W_PORT;
    case INI_PATH:   return W_FILE;
    default:         return W_TEXT;
    }
}

static bool build_section(const Ctx& c, const std::string& sec, Header& h, Sink sink, void* user) {
    h.flags = PF_LIST;
    snprintf(h.title, sizeof(h.title), "[%.24s]", sec.c_str());
    if (!sink) return true;
    std::vector<Ent> ents;
    entries(c.ini, sec, ents);
    for (const Ent& e : ents) {
        const char* d = dflt_of(e);
        const std::string shown = e.set ? e.value : std::string(d[0] ? d : "-");
        Field& f = blank(widget_of(e));
        two_col(f.text, e.key.c_str(), 19, shown.c_str());   // learn_freeze_after = 18
        f.flags = (e.set ? F_SET : F_DIM) | (e.cat ? 0 : F_RAW) | (e.cut ? F_LOCK : 0);
        if (f.widget == W_TOGGLE) f.num = bool_now(e);
        if (f.widget == W_FILE) f.aux[0] = pick::accept_for(section_type(sec).c_str(), e.key.c_str());
        put(f.sec, sec.c_str(), 31);
        put(f.key, e.key.c_str(), 31);
        put(f.edit, e.cut ? "Too long: edit it on a PC" : e.set ? e.value.c_str() : d, 63);
        if (wifi_secret::is_key(sec.c_str(), e.key.c_str())) f.edit[0] = 0;   // typed anew, never edited
        snprintf(f.line1, sizeof(f.line1), "= %.26s", shown.c_str());
        put(f.line2, e.cat ? e.cat->desc : "Not in the catalog", 28);
        sink(f, user);
    }
    Field& f = blank(W_ADD);
    strcpy(f.text, " Add a key...");
    put(f.sec, sec.c_str(), 31);
    if (ents.size() >= MAX_KEYS) { f.flags = F_LOCK; strcpy(f.edit, "No room for more keys"); }
    strcpy(f.line2, "A key the catalog lacks");
    sink(f, user);
    return true;
}

// -------------------- "ini" / "types" --------------------

static void build_ini(const Ctx& c, Header& h, Sink sink, void* user) {
    h.flags = PF_LIST;
    strcpy(h.title, "Sections of mzpico.ini:");
    if (!sink) return;
    std::vector<Sec> secs;
    sections(c.ini, secs);
    for (size_t i = 0; i < secs.size(); i++) {
        const Sec& s = secs[i];
        const IniSection* t = ini_section_find(s.type.c_str());
        const char* d = (s.flags & 4) ? "(switched off)" : !(s.flags & 1) ? "(unknown type)"
                      : !(s.flags & 2) ? "(other board)" : t ? t->desc : "";
        Field& f = blank(W_LINK);
        two_col(f.text, s.name.c_str(), 10, d);
        if (menu_section(s.type)) f.flags = F_PROT;
        put(f.key, s.name.c_str(), 31);
        put(f.sec, s.type.c_str(), 31);
        strcpy(f.line2, "CR: its settings");
        sink(f, user);
    }
    Field& f = blank(W_ADD);
    strcpy(f.text, " Add a section...");
    strcpy(f.line2, "A device or [cloud]");
    sink(f, user);
}

static void build_types(Header& h, Sink sink, void* user) {
    h.flags = PF_LIST;
    h.title[0] = 0;                           // the section list's title stays
    if (!sink) return;
    unsigned n = 0;
    for (int i = 0; i < ini_section_count() && n < 12; i++) {
        const IniSection& s = ini_section(i);
        if (!ini_section_supported(s)) continue;
        Field& f = blank(W_ACTION);
        two_col(f.text, s.name, 10, s.desc);
        put(f.key, s.name, 31);
        strcpy(f.line2, "Pick the type to add");
        sink(f, user);
        n++;
    }
}

// -------------------- "Devices" / "dev=<section>": on/off and base port --------------------

static const char DEVICES[] = "Devices";      // the page's name is its label in the page list
static const char DEV_PAGE[] = "dev=";        // + the section: one device

struct Dev {
    std::string sec, type;        // the section (one not in the file: the type's name)
    const IniSection* cat;
    const DevPortInfo* info;
    bool there;                   // the ini has the section
    bool usable;                  // this board runs the type
    bool on;                      // there, usable and not enabled=false: boot starts it
};

// Every device section of the ini, in its order (= registration order),
// then the device types it does not have: for the user those are simply off
static void devices(const char* ini, std::vector<Dev>& out) {
    std::vector<Sec> secs;
    scan(ini, &secs, nullptr, nullptr);       // all of them: one past the list's end still holds ports
    for (const Sec& s : secs) {
        const IniSection* cat = ini_section_find(s.type.c_str());
        const DevPortInfo* info = dev_port_find(s.type.c_str());
        if (!cat || !cat->device || !info) continue;
        const bool usable = (s.flags & 2) != 0;
        out.push_back({s.name, s.type, cat, info, true, usable, usable && !(s.flags & 4)});
    }
    const size_t in_file = out.size();
    for (int i = 0; i < ini_section_count(); i++) {
        const IniSection& cat = ini_section(i);
        const DevPortInfo* info = cat.device ? dev_port_find(cat.name) : nullptr;
        if (!info) continue;
        bool have = false;
        for (size_t k = 0; k < in_file && !have; k++) have = out[k].type == cat.name;
        if (!have) out.push_back({cat.name, cat.name, &cat, info, false, ini_section_supported(cat), false});
    }
}

static const Dev* device_find(const std::vector<Dev>& devs, const char* sec) {
    for (const Dev& d : devs) if (!strcasecmp(d.sec.c_str(), sec)) return &d;
    return nullptr;
}

// The ports boot gives the device; base: a base_port instead of the
// file's ("" = none: the defaults), nullptr = as the file says
static void ports_of(const char* ini, const Dev& d, const char* base, DevPorts& p, bool* en_set = nullptr) {
    std::vector<KV> kv;
    if (d.there) scan(ini, nullptr, d.sec.c_str(), &kv);
    const char *r = "", *w = "", *b = "";
    if (en_set) *en_set = false;
    for (const KV& e : kv) {
        if (!strcasecmp(e.k.c_str(), "read_ports")) r = e.v.c_str();
        else if (!strcasecmp(e.k.c_str(), "write_ports")) w = e.v.c_str();
        else if (!strcasecmp(e.k.c_str(), "base_port")) b = e.v.c_str();
        else if (en_set && !strcasecmp(e.k.c_str(), "enabled")) *en_set = true;
    }
    dev_resolve_ports(*d.info, r, w, base ? base : b, p);
}

struct Clash { int port; std::string other; bool full; };

// Would the device `sec`, switched on (with `base` as in ports_of), get a
// port that another running device has? The firmware wires two listeners
// to a port and silently drops a third; of two the first one answers
// reads and both get writes. The one sharing that is meant: reset strobes
// (sramdisk and ramdisk both listen for the read of 0xF8).
static bool clash(const char* ini, const char* sec, const char* base, Clash& out) {
    std::vector<Dev> devs;
    devices(ini, devs);
    const Dev* me = device_find(devs, sec);
    if (!me || !me->usable) return false;
    DevPorts mine, theirs;
    ports_of(ini, *me, base, mine);
    uint8_t shared[16] = {0};                 // other listeners on my read ports
    for (const Dev& o : devs) {
        if (&o == me || !o.on) continue;
        ports_of(ini, o, nullptr, theirs);
        const int port = dev_ports_collide(*me->info, mine, *o.info, theirs);
        if (port >= 0) { out = {port, o.sec, false}; return true; }
        for (uint8_t i = 0; i < mine.nr; i++)
            for (uint8_t j = 0; j < theirs.nr; j++)
                if (mine.rd[i] == theirs.rd[j] && ++shared[i] >= 2) { out = {mine.rd[i], "", true}; return true; }
    }
    return false;
}

static void clash_text(const Clash& k, bool saved, char* msg) {   // msg[29]
    if (k.full) snprintf(msg, 29, saved ? "Set, but %02X has 2 devices" : "Port %02X has two devices", (unsigned)k.port);
    else if (saved) snprintf(msg, 29, "Set, but %.9s uses %02X", k.other.c_str(), (unsigned)k.port);
    else snprintf(msg, 29, "Port %02X is used by %.9s", (unsigned)k.port, k.other.c_str());
}

// "Ports D8-DF", "Port F2", "Ports E9-EB F8"
static void ports_text(const DevPorts& p, char* o, size_t n) {
    uint8_t set[32] = {0};
    unsigned count = 0;
    for (uint8_t i = 0; i < p.nr; i++) set[p.rd[i] >> 3] |= (uint8_t)(1u << (p.rd[i] & 7));
    for (uint8_t i = 0; i < p.nw; i++) set[p.wr[i] >> 3] |= (uint8_t)(1u << (p.wr[i] & 7));
    for (unsigned v = 0; v < 256; v++) if (set[v >> 3] & (1u << (v & 7))) count++;
    size_t at = (size_t)snprintf(o, n, count == 1 ? "port" : "ports");
    for (unsigned v = 0; v < 256; v++) {
        if (!(set[v >> 3] & (1u << (v & 7)))) continue;
        unsigned e = v;
        while (e < 255 && (set[(e + 1) >> 3] & (1u << ((e + 1) & 7)))) e++;
        char r[8];
        if (e > v) snprintf(r, sizeof(r), " %02X-%02X", v, e); else snprintf(r, sizeof(r), " %02X", v);
        if (at + strlen(r) >= n) break;
        strcpy(o + at, r);
        at += strlen(r);
        v = e;
    }
}

// The switch-on rule for the pages in files of their own (setup_page_*.cpp)
bool dev_on_clash(const char* ini, const char* sec, char* msg) {
    Clash k;
    if (!clash(ini, sec, nullptr, k)) return false;
    clash_text(k, false, msg);
    return true;
}

static const char* board_needed(const Dev&) { return "Needs the Deluxe board"; }   // the only filter a device has

static void port_value(const DevPorts& p, char* o, size_t n) {
    if (p.fixed) snprintf(o, n, "fixed");
    else if (p.lists) snprintf(o, n, "list");
    else snprintf(o, n, "0x%02X", p.base);
}

static void build_devices(const Ctx& c, Header& h, Sink sink, void* user) {
    h.flags = PF_LIST;
    strcpy(h.title, "Device             On  Port");    // the columns: 19, 4, 5
    if (!sink) return;
    std::vector<Dev> devs;
    devices(c.ini, devs);
    if (devs.size() > MAX_ROWS - 1) devs.resize(MAX_ROWS - 1);
    for (const Dev& d : devs) {
        // "Floppy drives", and "Floppy drives 2" for [fdc2]
        std::string name = d.cat->desc;
        if (d.sec.size() > d.type.size()) name += " " + d.sec.substr(d.type.size());
        char val[16], port[8];
        DevPorts p;
        ports_of(c.ini, d, nullptr, p);
        port_value(p, port, sizeof(port));
        if (d.usable) snprintf(val, sizeof(val), "%-4s%s", d.on ? "on" : "off", port);
        else strcpy(val, "(Deluxe)");
        Field& f = blank(W_LINK);
        two_col(f.text, name.c_str(), 19, val);
        f.flags = (d.on ? 0 : F_DIM) | (d.usable ? 0 : F_LOCK) | (menu_section(d.type) ? F_PROT : 0);
        put(f.sec, d.sec.c_str(), 31);
        snprintf(f.key, sizeof(f.key), "%s%.27s", DEV_PAGE, d.sec.c_str());
        if (d.usable) {
            char pt[24];
            ports_text(p, pt, sizeof(pt));
            snprintf(f.line1, sizeof(f.line1), "%.9s: %s", d.sec.c_str(), pt);
            strcpy(f.line2, "CR: on/off and its port");
        } else {
            strcpy(f.edit, board_needed(d));
            strcpy(f.line1, board_needed(d));
        }
        sink(f, user);
    }
    // the every-key editor, a page of the setup program's own (setup.c)
    Field& f = blank(W_LINK);
    strcpy(f.text, "All settings (expert)...");
    strcpy(f.key, "ini");
    strcpy(f.line1, "Everything in mzpico.ini,");
    strcpy(f.line2, "section by section");
    sink(f, user);
}

static bool build_device(const Ctx& c, const char* sec, Header& h, Sink sink, void* user) {
    std::vector<Dev> devs;
    devices(c.ini, devs);
    const Dev* d = device_find(devs, sec);
    if (!d || !d->usable) return false;
    h.flags = PF_LIST;
    snprintf(h.title, sizeof(h.title), "[%.9s] %s", d->sec.c_str(), d->cat->desc);
    if (!sink) return true;
    DevPorts p;
    bool en_set;
    ports_of(c.ini, *d, nullptr, p, &en_set);
    char val[8];

    Field* f = &blank(W_TOGGLE);
    two_col(f->text, "Switched on", 19, d->on ? "yes" : "no");
    f->num = d->on;
    f->flags = (en_set ? F_SET : 0) | (menu_section(d->type) ? F_PROT : 0);   // F_SET: DEL has something to remove
    put(f->sec, d->sec.c_str(), 31);
    strcpy(f->key, "enabled");
    if (!d->there) strcpy(f->line1, "Not in the ini: CR adds it");
    strcpy(f->line2, "Applies after a restart");
    sink(*f, user);

    f = &blank(W_PORT);
    port_value(p, val, sizeof(val));
    two_col(f->text, "Base port", 19, val);
    f->flags = p.moved ? F_SET : 0;
    put(f->sec, d->sec.c_str(), 31);
    strcpy(f->key, "base_port");
    strcpy(f->edit, val);
    const char* lock = p.fixed ? "Fixed: MZ-800 system ports" : p.lists ? "Port lists: see All settings"
                     : !d->there ? "Switch it on first" : nullptr;
    if (lock) { f->flags |= F_LOCK; strcpy(f->edit, lock); }
    ports_text(p, f->line1, sizeof(f->line1));
    f->line1[0] = 'P';
    strcpy(f->line2, lock ? lock : "Hex as 0xD8. After a restart");
    sink(*f, user);

    if (!d->there) return true;
    f = &blank(W_LINK);
    strcpy(f->text, "All its settings...");
    put(f->sec, d->sec.c_str(), 31);
    snprintf(f->key, sizeof(f->key), "=%.30s", d->sec.c_str());
    strcpy(f->line2, "Every key of the section");
    sink(*f, user);
    return true;
}

#ifdef USE_PICO_W
// -------------------- "net": the NET relay, the WiFi page's advanced rows --------------------

static void build_net(const Ctx& c, Header& h, Sink sink, void* user) {
    static const char* const keys[2] = { "net_relay", "net_port" };
    static const char* const labels[2] = { "Relay host", "Relay port" };
    h.flags = PF_LIST;
    strcpy(h.title, "NET games relay (advanced):");
    if (!sink) return;
    std::vector<Ent> ents;
    entries(c.ini, "cloud", ents);
    for (int i = 0; i < 2; i++)
        for (const Ent& e : ents) {
            if (strcasecmp(e.key.c_str(), keys[i])) continue;
            const std::string shown = e.set ? e.value : std::string(dflt_of(e));
            Field& f = blank(widget_of(e));
            two_col(f.text, labels[i], 12, shown.c_str());
            f.flags = (e.set ? F_SET : F_DIM) | (e.cut ? F_LOCK : 0);
            strcpy(f.sec, "cloud");
            strcpy(f.key, keys[i]);
            put(f.edit, e.cut ? "Too long: edit it on a PC" : shown.c_str(), 63);
            snprintf(f.line1, sizeof(f.line1), "= %.26s", shown.c_str());
            strcpy(f.line2, "Applies after a restart");
            sink(f, user);
            break;
        }
}
#endif

// -------------------- "sound": the psg/ctc levels as sliders --------------------

struct SoundPage {
    Sink sink; void* user;
    unsigned n = 0;
    uint8_t y = 4;                // first slider row
    void add(const std::string& sec, const std::vector<Ent>& ents, const char* key, const char* label,
             uint8_t ctrl, bool pan, uint8_t chan, uint8_t port) {
        if (n >= 12 || y >= MSG_Y) return;    // never over the message row
        Field& f = blank(W_SLIDER);
        f.flags = F_LIVE | (pan ? F_PAN : 0);
        f.y = y++;
        f.num = 50;
        for (const Ent& e : ents)
            if (!strcasecmp(e.key.c_str(), key)) { f.num = level_of(e.set ? e.value.c_str() : dflt_of(e)); if (e.set) f.flags |= F_SET; break; }
        f.aux[0] = ctrl; f.aux[1] = chan; f.aux[2] = port;
        put(f.text, label, 28);
        put(f.sec, sec.c_str(), 31);
        put(f.key, key, 31);
        n++;
        sink(f, user);
    }
};

static void build_sound(const Ctx& c, Header& h, Sink sink, void* user) {
    static const char* const psg_keys[5] = { "volume", "tone0_pan", "tone1_pan", "tone2_pan", "noise_pan" };
    static const char* const psg_labels[5] = { "Volume", "Tone 1", "Tone 2", "Tone 3", "Noise" };
    h.flags = 0;
    h.title[0] = 0;
    if (!sink) return;
    std::vector<Sec> secs;
    sections(c.ini, secs);
    // the psg/ctc sections that this board runs (usable, enabled)
    bool any = false;
    for (const Sec& s : secs) if ((s.flags & 6) == 2 && (s.type == "psg" || s.type == "ctc")) any = true;
    if (!any) {
        info(sink, user, 3, "", "No sound device in the ini");
        info(sink, user, 4, "", "(see Devices, All settings)");
        return;
    }
    info(sink, user, 3, "", "Changes are heard at once");
    SoundPage p{sink, user};
    for (const Sec& s : secs) {
        if ((s.flags & 6) != 2) continue;
        if (s.type != "psg" && s.type != "ctc") continue;
        std::vector<Ent> ents;
        entries(c.ini, s.name, ents);
        if (p.n) p.y++;                       // a gap after the previous device
        if (s.type == "psg") {
            // the PSG's port (its first and only one), for the test sound
            uint8_t port = 0xF2;
            for (const Ent& e : ents)
                if (e.set && !strcasecmp(e.key.c_str(), "base_port")) {
                    uint32_t v;
                    if (parse_num(e.value.c_str(), v) && v <= 255) port = (uint8_t)v;
                    break;
                }
            for (uint8_t j = 0; j < 5; j++)
                p.add(s.name, ents, psg_keys[j], psg_labels[j], j, j != 0, j ? j - 1 : 0, port);
        } else {
            p.add(s.name, ents, "volume", "Beeper", 0, false, 4, 0xF2);
            p.add(s.name, ents, "pan", "Bp pan", 1, true, 4, 0xF2);
        }
    }
}

// -------------------- "card": what the card is and holds --------------------

static uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// "512 KB", "1.1 MB", "29.7 GB"
static void size_text(char* o, size_t n, uint32_t kb) {
    if (kb >= 1024UL * 1024UL)
        snprintf(o, n, "%lu.%lu GB", (unsigned long)(kb / (1024UL * 1024UL)), (unsigned long)((kb % (1024UL * 1024UL)) * 10 / (1024UL * 1024UL)));
    else if (kb >= 1024)
        snprintf(o, n, "%lu.%lu MB", (unsigned long)(kb / 1024), (unsigned long)((kb % 1024) * 10 / 1024));
    else
        snprintf(o, n, "%lu KB", (unsigned long)kb);
}

static const char* sd_maker(uint8_t mid) {
    switch (mid) {
    case 0x01: return "Panasonic";
    case 0x02: return "Toshiba";
    case 0x03: return "SanDisk";
    case 0x1B: return "Samsung";
    case 0x1D: return "ADATA";
    case 0x27: return "Phison";
    case 0x28: return "Lexar";
    case 0x31: return "Silicon Power";
    case 0x41: return "Kingston";
    case 0x74: return "Transcend";
    case 0x76: return "Patriot";
    case 0x82: return "Sony";
    case 0x9C: return "Angelbird";
    default:   return nullptr;
    }
}

static void build_card(const Ctx& c, Header& h, Sink sink, void* user) {
    h.flags = 0;
    h.title[0] = 0;
    if (!sink) return;
    const uint8_t* b = c.card;
    char line[48];
    uint8_t y = 3;
    int n;

    // the version: one word ("v0.7.0")
    snprintf(line, sizeof(line), "%s", (c.version && c.version[0]) ? c.version : "dev");
    if (char* sp = strchr(line, ' ')) *sp = 0;
    info(sink, user, y++, "Firmware ", line);
    snprintf(line, sizeof(line), "%s%s", (b[1] & 1) ? "Deluxe" : "Frugal", (b[1] & 0x80) ? ", Pico W" : "");
    info(sink, user, y++, "Board    ", line);
    snprintf(line, sizeof(line), "%u MB, %u MHz", b[2], b[53]);
    info(sink, user, y++, "Flash    ", line);
    for (int i = 0; i < 8; i++) snprintf(line + 2 * i, 3, "%02X", b[4 + i]);
    info(sink, user, y++, "Pico ID  ", line);
    const uint32_t up = le32(b + 12);
    n = 0;
    if (up >= 3600) n += snprintf(line + n, sizeof(line) - n, "%luh ", (unsigned long)(up / 3600));
    n += snprintf(line + n, sizeof(line) - n, "%lum", (unsigned long)((up / 60) % 60));
    if (up < 3600) snprintf(line + n, sizeof(line) - n, " %lus", (unsigned long)(up % 60));
    info(sink, user, y++, "Uptime   ", line);
    size_text(line, sizeof(line), le32(b + 16) / 1024);
    info(sink, user, y++, "RAM free ", line);
    info(sink, user, y++, "Config   ", b[3] == 1 ? "sd:/mzpico.ini" : b[3] == 2 ? "flash:/mzpico.ini" : "none (defaults)");

    y++;
    size_text(line, sizeof(line), le32(b + 20)); info(sink, user, y++, "flash:/  ", line);
    size_text(line, sizeof(line), le32(b + 24)); info(sink, user, y++, "  free   ", line);
    if (c.update && c.update[0]) info(sink, user, 20, "Update   ", c.update);
    y++;
    if (!b[28]) { info(sink, user, y++, "sd:/     ", "no card"); return; }
    size_text(line, sizeof(line), le32(b + 30)); info(sink, user, y++, "sd:/     ", line);
    size_text(line, sizeof(line), le32(b + 34)); info(sink, user, y++, "  free   ", line);
    // card identity from its CID register (fakes copy famous IDs)
    const char* m = sd_maker(b[38]);
    if (m) n = snprintf(line, sizeof(line), "%s ", m);
    else n = snprintf(line, sizeof(line), "maker %02X ", b[38]);
    for (int i = 41; i < 46; i++) if (b[i] >= 0x20 && b[i] < 0x7f) line[n++] = (char)b[i];
    line[n] = 0;
    info(sink, user, y++, "SD card  ", line);
    snprintf(line, sizeof(line), "%s, rev %u.%u", b[29] == 3 ? "SDHC/XC" : b[29] == 2 ? "SD v2" : b[29] == 1 ? "SD v1" : "unknown",
             b[46] >> 4, b[46] & 15);
    info(sink, user, y++, "Type     ", line);
    n = snprintf(line, sizeof(line), "%02X%02X%02X%02X", b[50], b[49], b[48], b[47]);
    if (b[51] || b[52]) snprintf(line + n, sizeof(line) - n, "  %u/%02u", 2000u + b[51], b[52]);
    info(sink, user, y++, "Serial   ", line);
}

// -------------------- the pages --------------------

bool needs_ini(const char* page) {
    return strcmp(page, "card") != 0 && strcmp(page, cfgpage::PAGE) != 0 && strcmp(page, updpage::PAGE) != 0 && strcmp(page, rxpage::PAGE) != 0;
}

bool needs_card(const char* page) {
    return !strcmp(page, "card");
}

// The pages in files of their own are called from the small build() and
// plan() below, not from under the frames of these two: core 1 has 4 KB
// of stack, and such a page may call FatFS (setup_page_ramdisks.cpp) or is
// followed by a mount (setup_page_drives.cpp)
__attribute__((noinline)) static bool build_here(const Ctx& c, const char* page, Header& h, Sink sink, void* user) {
    memset(&h, 0, sizeof(h));
    if (page[0] == '=' && page[1]) return build_section(c, page + 1, h, sink, user);
    if (!strcmp(page, "ini")) { build_ini(c, h, sink, user); return true; }
    if (!strcmp(page, "types")) { build_types(h, sink, user); return true; }
    if (!strcmp(page, "sound")) { build_sound(c, h, sink, user); return true; }
    if (!strcmp(page, DEVICES)) { build_devices(c, h, sink, user); return true; }
    if (!strncmp(page, DEV_PAGE, 4) && page[4]) return build_device(c, page + 4, h, sink, user);
#ifdef USE_PICO_W
    if (!strcmp(page, "net")) { build_net(c, h, sink, user); return true; }
#endif
    if (!strcmp(page, "card")) {
        if (!c.card) return false;
        build_card(c, h, sink, user);
        return true;
    }
    return false;
}

static const struct PageEntry { uint8_t kind; const char* label; uint8_t board; } PAGES[] = {   // board: 1 Deluxe, 2 Pico W
    { K_CARD, "Card", 0 },
    { K_WIFI, "WiFi", 2 },
    { K_SOUND, "Sound", 1 },
    { K_FORM, "Drives", 0 },        // floppy drives and the Quick Disk: setup_page_drives.cpp
    { K_FORM, rdpage::PAGE, 0 },    // the RAM disks, in plain words (setup_page_ramdisks.cpp)
    { K_CLOCK, "Clock", 0 },
    { K_FORM, menu_page::LIST, 0 }, // the boot menu's entries, what starts at power-on
    { K_FORM, cfgpage::PAGE, 0 },   // where the ini is, whole settings loaded (setup_page_config.cpp)
    { K_FORM, DEVICES, 0 },         // advanced: on/off and base ports, every key
    { K_FORM, rxpage::PAGE, 2 },    // files from a PC's browser (setup_page_receive.cpp)
    { K_FORM, updpage::PAGE, 0 },   // another firmware version (setup_page_update.cpp)
    { K_EXIT, "Exit", 0 },          // last: save, restart, leave
};
static_assert(sizeof(PAGES) / sizeof(PAGES[0]) <= MAX_PAGES, "a bit per page, and the Z80's table");

static bool on_board(const PageEntry& p) {
#ifndef BOARD_DELUXE
    if (p.board == 1) return false;
#endif
#ifndef USE_PICO_W
    if (p.board == 2) return false;
#endif
    return true;
}

unsigned pages(uint8_t* out, unsigned max) {
    unsigned n = 0;
    for (const auto& p : PAGES) {
        if (!on_board(p)) continue;
        if (n == max) break;
        uint8_t* r = out + n++ * PAGE_SIZE;
        memset(r, 0, PAGE_SIZE);
        r[0] = p.kind;
        strncpy(reinterpret_cast<char*>(r + 1), p.label, 8);
    }
    return n;
}

int page_index(uint8_t kind, const char* label) {
    int n = 0;
    for (const auto& p : PAGES) {
        if (!on_board(p)) continue;
        if (p.kind == kind && (!label || !strcmp(p.label, label))) return n;
        n++;
    }
    return -1;
}

// -------------------- OP_SET --------------------

struct Find { const char* key; int i, at; };

static void find_sink(const Field& f, void* user) {
    Find* w = static_cast<Find*>(user);
    if (w->at < 0 && f.widget != W_ADD && !strcasecmp(f.key, w->key)) w->at = w->i;
    w->i++;
}

uint8_t find_row(const Ctx& c, const char* page, const char* key) {
    Header h;
    Find w{key, 0, -1};
    if (!build(c, page, h, find_sink, &w) || w.at < 0 || w.at >= (int)MAX_ROWS) return 0xFF;
    return (uint8_t)w.at;
}

void refuse(Plan& p, const char* msg) {
    p.code = 1;
    put(p.msg, msg, 28);
}

// A new section of a type: the type name, or type2, type3... for a second
// device of the same type; [cloud]/[menu]/[clock] exist at most once
static bool plan_type(const Ctx& c, const char* type, Plan& p) {
    const IniSection* t = ini_section_find(type);
    if (!t || !ini_section_supported(*t)) return false;
    std::vector<Sec> secs;
    sections(c.ini, secs);
    std::string name = t->name;
    unsigned n = 2;
    for (;; n++) {
        bool there = false;
        for (const Sec& s : secs) if (!strcasecmp(s.name.c_str(), name.c_str())) { there = true; break; }
        if (!there) break;
        if (!t->device) { refuse(p, "It is already there"); return true; }
        name = std::string(t->name) + std::to_string(n);
    }
    put(p.name, name.c_str(), 31);
    p.row = 0;
    if (t->device) { p.write = true; p.wsec = name; p.wkey = "enabled"; p.wval = "true"; }
    // a second device of a type (fdc2...) collides with the first on its
    // default ports: its page opens on base_port. A [cloud]/[menu] appears
    // once one of its keys is set.
    if (n > 2) {
        strcpy(p.msg, "Give it its own base_port");
        p.find_page = "=" + name;
        p.find_key = "base_port";
    }
    return true;
}

// "dev=<section>": the device's switch and its base port. A change that
// would put it on a port of another running device is refused here (the
// "All settings" only warns: it is the editor for everything the file allows)
static bool plan_device(const Ctx& c, const char* page, uint8_t act, const char* key, const char* value, Plan& p) {
    std::vector<Dev> devs;
    devices(c.ini, devs);
    const Dev* d = device_find(devs, page + 4);
    if (!d || !d->usable) return false;
    Clash k;
    std::string v;
    if (!strcasecmp(key, "enabled")) {
        if (act != ACT_NEXT && act != ACT_DEFAULT) return false;
        const bool on = act == ACT_DEFAULT || !d->on;
        if (!on) {
            if (menu_section(d->type)) { refuse(p, "Needed for the menu"); return true; }
            v = "false";
        } else {
            if (clash(c.ini, d->sec.c_str(), nullptr, k)) { p.code = 1; clash_text(k, false, p.msg); return true; }
            if (!d->there) v = "true";            // the section appears with its first key
        }
    } else if (!strcasecmp(key, "base_port")) {
        if (act != ACT_SET && act != ACT_DEFAULT) return false;
        DevPorts cur;
        ports_of(c.ini, *d, nullptr, cur);
        if (cur.fixed) { refuse(p, "Fixed: MZ-800 system ports"); return true; }
        if (cur.lists) { refuse(p, "Port lists: see All settings"); return true; }
        if (!d->there) { refuse(p, "Switch it on first"); return true; }
        const DevPortInfo& t = *d->info;
        const uint8_t dflt = t.nwrite ? t.wr[0] : t.rd[0];
        uint32_t n = dflt;
        if (act == ACT_SET && value[0]) {
            const unsigned span = t.nread > t.nwrite ? t.nread : t.nwrite;
            if (!parse_num(value, n) || n > 255) { refuse(p, "Range 0x00-0xFF"); return true; }
            if (n + span > 256) { p.code = 1; snprintf(p.msg, sizeof(p.msg), "Too high: it has %u ports", span); return true; }
        }
        // the ROM looks for the SRAM card at 0xF8 only: elsewhere no menu at start
        if (d->type == "sramdisk" && n != dflt) { refuse(p, "The ROM boots it only at F8"); return true; }
        if (n != dflt) { char t4[8]; snprintf(t4, sizeof(t4), "0x%02X", (unsigned)n); v = t4; }
        if (clash(c.ini, d->sec.c_str(), v.c_str(), k)) {
            if (d->on) { p.code = 1; clash_text(k, false, p.msg); return true; }
            clash_text(k, true, p.msg);           // switched off: it gets in nobody's way yet
        }
    } else return false;
    p.write = true;
    p.wsec = d->sec;
    p.wkey = key;
    p.wval = v;
    if (!p.msg[0]) strcpy(p.msg, "Set: save+restart on Exit");
    p.find_page = page;
    p.find_key = key;
    return true;
}

__attribute__((noinline)) static bool plan_here(const Ctx& c, const char* page, uint8_t act, const char* sec, const char* key, const char* value, Plan& p) {
    if (!strcmp(page, "types")) return act == ACT_SET && plan_type(c, key, p);
    if (!strncmp(page, DEV_PAGE, 4) && page[4]) return plan_device(c, page, act, key, value, p);
#ifdef USE_PICO_W
    const bool net = !strcmp(page, "net");    // two keys of [cloud]
#else
    const bool net = false;
#endif
    if ((!net && (page[0] != '=' || !page[1])) || !key[0] || act > ACT_PROBE) return false;
    if (net && (act == ACT_PROBE || (strcasecmp(key, "net_relay") && strcasecmp(key, "net_port")))) return false;
    const std::string section = net ? "cloud" : sec[0] ? sec : page + 1;
    const std::string type = section_type(section);
    // the scrambled key has no row of its own: it is the wifi_password row,
    // and what is typed there is stored scrambled (unicard applyConfig)
    const int secret = wifi_secret::is_key(section.c_str(), key);
    if (secret) key = wifi_secret::KEY_PLAIN;
#ifdef MZPICO_WIFI_SECRET
    if (secret && act == ACT_SET && value[0] && (strlen(value) < 8 || strlen(value) > wifi_secret::PASS_MAX)) { refuse(p, "Password: 8-63 characters"); return true; }
#else
    // no WiFi on this board: the row only hides and removes (DEL) a password
    if (secret && act == ACT_SET && value[0]) { refuse(p, "WiFi needs a Pico W"); return true; }
#endif
    std::vector<Ent> ents;
    entries(c.ini, section, ents);
    size_t i = 0;
    for (; i < ents.size(); i++) if (!strcasecmp(ents[i].key.c_str(), key)) break;
    if (act == ACT_PROBE) {
        // one that already exists (catalog or file, any case) is not added twice
        if (i < ents.size()) { refuse(p, "Already here: edit it"); p.row = (uint8_t)i; }
        else if (ents.size() >= MAX_KEYS) refuse(p, "No room for more keys");
        return true;
    }
    static const Ent raw{nullptr, "", "", false, false};
    const Ent& e = i < ents.size() ? ents[i] : raw;
    const uint8_t type_id = e.cat ? e.cat->type : (uint8_t)INI_STRING;
    if (e.cut) { refuse(p, "Too long: edit it on a PC"); return true; }
    std::string v;
    if (act == ACT_NEXT) {
        if (type_id == INI_BOOL) {
            const bool b = !bool_now(e);
            if (!b && !strcasecmp(key, "enabled") && menu_section(type)) { refuse(p, "Needed for the menu"); return true; }
            // back to the default: the key goes (the default is what is left)
            const char* d = dflt_of(e);
            if (!(d[0] && bool_of(d) == (b ? 1 : 0))) v = b ? "true" : "false";
        } else if (type_id == INI_CHOICE) {
            v = next_choice(e.cat->choices, e.set ? e.value.c_str() : dflt_of(e));
            if (!strcasecmp(v.c_str(), "auto")) v.clear();   // auto = the key omitted
        } else { refuse(p, ""); return true; }
    } else if (act == ACT_SET) {
        v = value;
        if ((type_id == INI_INT || type_id == INI_PORT) && v[0]) {
            uint32_t n;
            if (!parse_num(value, n) || n > 0x7FFFFFFFUL || (int32_t)n < e.cat->min || (int32_t)n > e.cat->max) {
                if (type_id == INI_PORT) snprintf(p.msg, sizeof(p.msg), "Range 0x%02X-0x%02X", (unsigned)(uint8_t)e.cat->min, (unsigned)(uint8_t)e.cat->max);
                else snprintf(p.msg, sizeof(p.msg), "Range %lu-%lu", (unsigned long)(uint32_t)e.cat->min, (unsigned long)(uint32_t)e.cat->max);
                p.code = 1;
                return true;
            }
        }
    }
    p.write = true;
    p.wsec = section;
    p.wkey = key;
    p.wval = v;
    strcpy(p.msg, "Set: save+restart on Exit");
    // a device switched on, or moved, onto a port of another running device:
    // "All settings" says so (the device's own page refuses it)
    {
        const bool en = !strcasecmp(key, "enabled"), port = !strcasecmp(key, "base_port");
        std::vector<Dev> devs;
        if (en || port) devices(c.ini, devs);
        const Dev* d = device_find(devs, section.c_str());
        Clash k;
        if (d && d->usable && (en ? (v.empty() || bool_of(v.c_str()) != 0) : d->on)
            && clash(c.ini, section.c_str(), port ? v.c_str() : nullptr, k)) clash_text(k, true, p.msg);
    }
    p.find_page = page;
    p.find_key = key;
    return true;
}

bool build(const Ctx& c, const char* page, Header& h, Sink sink, void* user) {
    if (!strcmp(page, cfgpage::PAGE)) return cfgpage::build(h, sink, user);
    if (!strcmp(page, updpage::PAGE)) return updpage::build(h, sink, user);
    if (!strcmp(page, rxpage::PAGE)) return rxpage::build(h, sink, user);
    const bool rd = rdpage::is_page(page), drv = !rd && drives::is_page(page), menu = !rd && !drv && menu_page::is_page(page);
    if (rd || drv || menu) memset(&h, 0, sizeof(h));
    if (rd) return rdpage::build(c, page, h, sink, user);
    if (drv) return drives::build(c, page, h, sink, user);
    if (menu) return menu_page::build(c, page, h, sink, user);
    if (srpage::is_page(page)) return srpage::build(c, page, h, sink, user, build_here);   // the SRAM card's own rows
    return build_here(c, page, h, sink, user);
}

bool plan(const Ctx& c, const char* page, uint8_t act, const char* sec, const char* key, const char* value, Plan& p) {
    if (rdpage::is_page(page)) return rdpage::plan(c, page, act, sec, key, value, p);
    // Devices -> "Switched on" for a RAM disk that is not in the file: the
    // RAM disks page creates it (its default storage, its fit check). From
    // here, not from plan_device under plan_here's frame: it calls FatFS
    if (!strncmp(page, DEV_PAGE, 4) && !strcasecmp(key, "enabled") && (act == ACT_NEXT || act == ACT_DEFAULT) && rdpage::plan_new(c, act, page + 4, p)) {
        if (!p.code) { p.find_page = page; p.find_key = "enabled"; }
        return true;
    }
    if (srpage::is_page(page) && srpage::is_key(key)) return srpage::plan(c, page, act, key, value, p);
    if (drives::is_page(page)) return drives::plan(c, page, act, key, value, p);
    if (menu_page::is_page(page)) {
        if (!menu_page::plan(c, page, act, key, value, p)) return false;
        // "At power-on": another image for the SRAM card, whose own keys must
        // still lead to a menu. From here, not under menu_page::plan's frame
        if (p.write && p.wkey == "image") srpage::guard_image(c, p);
        return true;
    }
    return plan_here(c, page, act, sec, key, value, p);
}

// -------------------- records --------------------

void pack_header(const Header& h, unsigned rows, uint16_t unsaved, uint8_t* out) {
    memset(out, 0, ROW_SIZE);
    out[0] = VERSION;
    out[1] = (uint8_t)(h.flags | (unsaved >> 8) << 4);
    out[2] = (uint8_t)rows;
    out[3] = (uint8_t)unsaved;
    memcpy(out + 4, h.title, 28);
}

void pack_row(const Field& f, uint8_t* out) {
    memset(out, 0, ROW_SIZE);
    out[0] = f.widget; out[1] = f.flags; out[2] = f.y; out[3] = f.num;
    memcpy(out + 4, f.text, 28);
}

void pack_field(const Field& f, uint8_t* out) {
    memset(out, 0, FIELD_SIZE);
    out[0] = f.widget; out[1] = f.flags; out[2] = f.num;
    memcpy(out + 3, f.aux, 3);
    memcpy(out + 8, f.sec, 31);
    memcpy(out + 40, f.key, 31);
    memcpy(out + 72, f.edit, 63);
    memcpy(out + 136, f.line1, 28);
    memcpy(out + 165, f.line2, 28);
}

void pack_result(const Plan& p, uint8_t* out) {
    memset(out, 0, RESULT_SIZE);
    out[0] = p.code; out[1] = p.row;
    memcpy(out + 2, p.msg, 28);
    memcpy(out + 31, p.name, 31);
}

}  // namespace form
