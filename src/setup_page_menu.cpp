// The Settings page "Menu": see setup_page_menu.hpp. Like setup_form.cpp
// this works on the ini text the caller read, so the host harness runs it
// unchanged.
#include "setup_page_menu.hpp"
#include "setup_picker.hpp"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <utility>
#include <vector>

namespace form {
namespace menu_page {

const char LIST[] = "Menu";
static const char SUB[] = "menu=";            // + the entry's ini key
static const char K_ADD[] = "+";
static const char K_POWER[] = "power";
static const char K_UP[] = "Move up";         // the two order rows of an entry's page
static const char K_DOWN[] = "Move down";
static const char RESERVED[] = "FQCMS";       // the menu program's own keys

static constexpr unsigned PAGE_W = 28;        // the page panel, in characters
static constexpr unsigned MAX_LISTED = MAX_ROWS - 2;   // entries the list holds (+ add, power-on)
static constexpr uint8_t MV_SWAP = 1, MV_RENAME = 2;   // Plan::move: ini_move::Op (ini_move.hpp)

struct Item {
    std::string key;            // the ini key, "key_b"
    std::string name, target;   // the value's two halves
    char k;                     // the menu key, upper case as menu.c makes it
    bool valid;                 // has a '|': a name and a target
    bool counts;                // the menu program takes it (the '|' is within what GETCONFIG sends)
    bool shown;                 // among the first MAX_ENTRIES that count
    bool cut;                   // too long to be edited here
};

struct Menu {
    std::vector<Item> items;
    unsigned valid = 0;         // entries the menu program takes
    std::string sram;           // the sramdisk section ("" = the ini has none)
    std::string image;          // its image key
    bool image_set = false;
};

// Which entries the menu program shows: the first MAX_ENTRIES it takes, in
// the file's order
static void mark(Menu& m) {
    m.valid = 0;
    for (Item& it : m.items) {
        it.shown = it.counts && m.valid < MAX_ENTRIES;
        if (it.counts) m.valid++;
    }
}

// [menu] as iniparser keeps it: a repeated key holds its last value at its
// first place. The first sramdisk-type section is the one boot starts first.
static void load(const char* ini, Menu& m) {
    std::string a, v;
    bool in_menu = false, in_sram = false;
    std::vector<std::string> raw;             // the values, by item
    if (!ini) return;
    for (const char* p = ini; *p; ) {
        const char* nl = strchr(p, '\n');
        const char* e = nl ? nl : p + strlen(p);
        const int t = ini_line(p, e, a, v);
        if (t == 1) {
            in_menu = !strcasecmp(a.c_str(), "menu");
            if (m.sram.empty() && section_type(a) == "sramdisk") m.sram = a;
            in_sram = !m.sram.empty() && !strcasecmp(a.c_str(), m.sram.c_str());
        } else if (t == 2) {
            if (in_sram && !strcasecmp(a.c_str(), "image")) { m.image = v; m.image_set = true; }
            if (in_menu && a.size() > 4 && !strncasecmp(a.c_str(), "key_", 4)) {
                size_t i = 0;
                for (; i < m.items.size(); i++) if (!strcasecmp(m.items[i].key.c_str(), a.c_str())) break;
                if (i == m.items.size()) {
                    m.items.push_back({lower(a), "", "", (char)toupper((unsigned char)a[4]), false, false, false, false});
                    raw.push_back(v);
                } else raw[i] = v;
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    for (size_t i = 0; i < m.items.size(); i++) {
        Item& it = m.items[i];
        const size_t bar = raw[i].find('|');
        it.valid = bar != std::string::npos;
        it.name = raw[i].substr(0, bar);
        if (it.valid) it.target = raw[i].substr(bar + 1);
        it.cut = raw[i].size() > VALUE_MAX || it.key.size() > 31 - (sizeof(SUB) - 1);
        it.counts = it.valid && bar < VALUE_MAX;
    }
    mark(m);
}

static const Item* find(const Menu& m, const char* key, size_t* at = nullptr) {
    for (size_t i = 0; i < m.items.size(); i++)
        if (!strcasecmp(m.items[i].key.c_str(), key)) { if (at) *at = i; return &m.items[i]; }
    return nullptr;
}

static const Item* on_key(const Menu& m, char k, const Item* but) {
    for (const Item& it : m.items) if (&it != but && it.k == k) return &it;
    return nullptr;
}

static bool reserved(char k) { return k && strchr(RESERVED, k) != nullptr; }

// Another entry earlier in the file has its key: the menu starts that one
static bool key_taken(const Menu& m, const Item& it) {
    return !reserved(it.k) && on_key(m, it.k, nullptr) != &it;
}

// -------------------- text --------------------

static Field g_field;     // the row being composed (one context: core 1)

static Field& blank(uint8_t widget) {
    memset(&g_field, 0, sizeof(g_field));
    g_field.widget = widget;
    return g_field;
}

static void put(char* d, const char* s, size_t n) {   // d holds n + 1
    strncpy(d, s, n);
    d[n] = 0;
}

static void two_col(char* o, const char* a, unsigned w, const char* t) {
    unsigned i = 0;
    while (*a && i + 1 < w) o[i++] = *a++;
    while (i < w) o[i++] = ' ';
    strncpy(o + w, t, PAGE_W - w);
    o[PAGE_W] = 0;
}

// The end of a long text: "..ames/flappy.mzf"
static std::string tail(const std::string& s, size_t w) {
    if (s.size() <= w) return s;
    return w > 2 ? ".." + s.substr(s.size() - (w - 2)) : s.substr(s.size() - w);
}

// A target without its directory
static std::string base(const std::string& target) {
    const size_t sl = target.find_last_of('/');
    return sl == std::string::npos ? target : target.substr(sl + 1);
}

static char shown_key(char k) { return (k >= 0x21 && k < 0x7f) ? k : '?'; }

// What a new entry is called: the file's name without its extension
static std::string default_name(const std::string& target, size_t room) {
    std::string n;
    if (target == "@basic") n = "Basic";
    else if (target == "@explorer") n = "Explorer";
    else if (target == "@setup") n = "Settings";
    else if (target == "@menu") n = "Boot menu";
    else {
        n = base(target);
        const size_t dot = n.find_last_of('.');
        if (dot != std::string::npos && dot) n.resize(dot);
        for (auto& ch : n) if (ch == '|') ch = ' ';
    }
    while (!n.empty() && n[0] == ' ') n.erase(0, 1);
    if (n.empty()) n = "Program";
    if (n.size() > NAME_MAX) n.resize(NAME_MAX);
    if (n.size() > room) n.resize(room);
    while (!n.empty() && n.back() == ' ') n.pop_back();
    return n;
}

static bool is_special(uint8_t accept, const char* v) {
    const char* s;
    for (unsigned i = 0; (s = pick::special(accept, i)) != nullptr; i++) if (!strcmp(s, v)) return true;
    return false;
}

static std::string trimmed(const char* v) {
    std::string s = v;
    while (!s.empty() && s[0] == ' ') s.erase(0, 1);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

// -------------------- the rows --------------------

static const char* power_label(const Menu& m, std::string& hold) {
    if (!m.image_set || m.image.empty() || m.image == "@menu") return "Boot menu";
    if (m.image == "@explorer") return "File explorer";
    hold = tail(base(m.image), PAGE_W - 13);
    return hold.c_str();
}

static void build_list(const Menu& m, Header& h, Sink sink, void* user) {
    h.flags = PF_LIST;
    strcpy(h.title, "Key and name          Starts");
    if (!sink) return;
    const size_t n = m.items.size() < MAX_LISTED ? m.items.size() : MAX_LISTED;
    for (size_t i = 0; i < n; i++) {
        const Item& it = m.items[i];
        Field& f = blank(W_LINK);
        // "B Basic               @basic": the name whole, the target in what is left
        memset(f.text, ' ', PAGE_W);
        f.text[0] = shown_key(it.k);
        const std::string name = it.name.substr(0, NAME_MAX);
        memcpy(f.text + 2, name.data(), name.size());
        const int room = (int)PAGE_W - 2 - (int)name.size() - 1;
        if (room >= 4 && it.valid) {
            std::string t = base(it.target);
            if (t.size() > (size_t)room) { t.resize(room - 1); t += '~'; }
            memcpy(f.text + PAGE_W - t.size(), t.data(), t.size());
        }
        for (int e = PAGE_W; e > 0 && f.text[e - 1] == ' '; e--) f.text[e - 1] = 0;
        f.flags = F_SET | (it.shown ? 0 : F_DIM) | (it.cut ? F_LOCK : 0);
        put(f.sec, it.key.c_str(), 31);
        snprintf(f.key, sizeof(f.key), "%s%.26s", SUB, it.key.c_str());
        if (it.cut) strcpy(f.edit, "Too long: edit it on a PC");
        else snprintf(f.edit, sizeof(f.edit), "Remove %c from the menu? Y/N", shown_key(it.k));   // DEL asks this
        if (it.valid) snprintf(f.line1, sizeof(f.line1), "-> %s", tail(it.target, PAGE_W - 3).c_str());
        else strcpy(f.line1, "Starts nothing: no target");
        if (it.cut) strcpy(f.line2, "Too long: edit it on a PC");
        else if (!it.valid) strcpy(f.line2, "CR: give it a target");
        else if (!it.shown) snprintf(f.line2, sizeof(f.line2), "Not shown: the menu holds %u", MAX_ENTRIES);
        else if (it.name.size() > NAME_MAX) snprintf(f.line2, sizeof(f.line2), "Name over %u: it is cut", NAME_MAX);
        else if (it.k == 'S') strcpy(f.line2, "Takes S: Settings is hidden");
        else if (reserved(it.k)) snprintf(f.line2, sizeof(f.line2), "%c is built in: use another", it.k);
        else if (key_taken(m, it)) strcpy(f.line2, "Its key is taken: change it");
        else strcpy(f.line2, "CR: change   DEL: remove");
        sink(f, user);
    }
    char t[32];
    Field* f = &blank(W_FILE);
    snprintf(t, sizeof(t), "%u of %u", m.valid < MAX_ENTRIES ? m.valid : MAX_ENTRIES, MAX_ENTRIES);
    two_col(f->text, " Add an entry...", 20, t);
    f->aux[0] = pick::A_RUN;
    strcpy(f->key, K_ADD);
    strcpy(f->sec, "menu");
    if (m.valid >= MAX_ENTRIES || m.items.size() >= MAX_LISTED) {
        f->flags = F_LOCK;
        snprintf(f->edit, sizeof(f->edit), "The menu is full: %u entries", MAX_ENTRIES);
    }
    snprintf(f->line1, sizeof(f->line1), "Your own entries: up to %u", MAX_ENTRIES);
    strcpy(f->line2, "CR: pick what it starts");
    sink(*f, user);

    std::string hold;
    f = &blank(W_FILE);
    two_col(f->text, "At power-on", 13, power_label(m, hold));
    f->aux[0] = pick::A_MZF;
    strcpy(f->key, K_POWER);
    put(f->sec, m.sram.c_str(), 31);
    const bool program = m.image_set && !m.image.empty() && m.image[0] != '@';
    f->flags = m.image_set ? F_SET : F_DIM;
    put(f->edit, m.image_set && !m.image.empty() ? m.image.c_str() : "@menu", 63);
    if (m.sram.empty()) { f->flags = F_LOCK | F_DIM; strcpy(f->edit, "No SRAM card: see Devices"); }
    else if (m.image.size() > 63) { f->flags |= F_LOCK; strcpy(f->edit, "Too long: edit it on a PC"); }
    if (m.sram.empty()) strcpy(f->line1, "No SRAM card: see Devices");
    else snprintf(f->line1, sizeof(f->line1), "= %s", tail(m.image_set && !m.image.empty() ? m.image : "@menu", PAGE_W - 2).c_str());
    strcpy(f->line2, program ? "No boot menu then! DEL: menu" : "Applies after a restart");
    sink(*f, user);
}

// "2nd" for 1-99 into o (5 bytes); returns its end. No printf: plan_move
// calls it at the deep end of the stack
static char* ordinal(unsigned n, char* o) {
    const char* suf = "th";
    if (n % 100 < 11 || n % 100 > 13) suf = n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
    n %= 100;
    if (n >= 10) *o++ = (char)('0' + n / 10);
    *o++ = (char)('0' + n % 10);
    *o++ = suf[0];
    *o++ = suf[1];
    *o = 0;
    return o;
}

// One of the two order rows. The neighbour it would pass is named; at the
// end of the list the row is locked and says so.
static void move_row(const Menu& m, size_t at, bool up, Sink sink, void* user) {
    const size_t n = m.items.size();
    const bool end = up ? at == 0 : at + 1 >= n;
    Field* f = &blank(W_CHOICE);
    strcpy(f->text, up ? K_UP : K_DOWN);
    strcpy(f->key, up ? K_UP : K_DOWN);
    put(f->sec, m.items[at].key.c_str(), 31);
    if (end) {
        f->flags = F_LOCK | F_DIM;
        strcpy(f->edit, n < 2 ? "It is the only entry" : up ? "It is the first already" : "It is the last already");
        strcpy(f->line1, f->edit);
    } else {
        const Item& o = m.items[up ? at - 1 : at + 1];
        snprintf(f->line1, sizeof(f->line1), "Goes %s: %.16s", up ? "above" : "below", o.name.empty() ? o.key.c_str() : o.name.c_str());
        strcpy(f->line2, up ? "CR: one place up" : "CR: one place down");
    }
    sink(*f, user);
}

static void build_entry(const Menu& m, const Item* it, size_t at, Header& h, Sink sink, void* user) {
    h.flags = PF_LIST;
    if (!it) return;                          // gone (its key changed): an empty page, back to the list
    // "Menu entry B        2nd of 5": its place among the entries, which the two order rows change
    char place[16];
    snprintf(h.title, sizeof(h.title), "Menu entry %c", shown_key(it->k));
    snprintf(ordinal((unsigned)at + 1, place), 8, " of %u", (unsigned)m.items.size());
    const size_t tl = strlen(h.title), pl = strlen(place);
    memset(h.title + tl, ' ', PAGE_W - tl);
    memcpy(h.title + PAGE_W - pl, place, pl + 1);
    if (!sink) return;
    const uint8_t lock = it->cut ? F_LOCK : 0;
    static const char too_long[] = "Too long: edit it on a PC";
    char t[4] = { shown_key(it->k), 0 };

    Field* f = &blank(W_TEXT);
    two_col(f->text, "Key", 8, t);
    f->flags = lock;
    put(f->sec, it->key.c_str(), 31);
    strcpy(f->key, "Key");
    strcpy(f->edit, lock ? too_long : t);
    strcpy(f->line1, "A-Z or 0-9; F Q C M S taken");
    strcpy(f->line2, "The key to press in the menu");
    sink(*f, user);

    f = &blank(W_TEXT);
    two_col(f->text, "Name", 8, it->name.c_str());
    f->flags = lock;
    put(f->sec, it->key.c_str(), 31);
    strcpy(f->key, "Name");
    put(f->edit, lock ? too_long : it->name.c_str(), 63);
    snprintf(f->line1, sizeof(f->line1), "%u of %u characters", (unsigned)it->name.size(), NAME_MAX);
    strcpy(f->line2, "The text the menu shows");
    sink(*f, user);

    f = &blank(W_FILE);
    two_col(f->text, "Starts", 8, it->valid ? tail(it->target, PAGE_W - 8).c_str() : "-");
    f->flags = lock;
    f->aux[0] = pick::A_RUN;
    put(f->sec, it->key.c_str(), 31);
    strcpy(f->key, "Starts");
    put(f->edit, lock ? too_long : it->target.c_str(), 63);
    snprintf(f->line1, sizeof(f->line1), "= %s", tail(it->target, PAGE_W - 2).c_str());
    strcpy(f->line2, "CR: pick a program or disk");
    sink(*f, user);

    move_row(m, at, true, sink, user);
    move_row(m, at, false, sink, user);
}

bool is_page(const char* page) {
    return !strcmp(page, LIST) || (!strncmp(page, SUB, sizeof(SUB) - 1) && page[sizeof(SUB) - 1]);
}

bool build(const Ctx& c, const char* page, Header& h, Sink sink, void* user) {
    Menu m;
    load(c.ini, m);
    if (!strcmp(page, LIST)) build_list(m, h, sink, user);
    else {
        size_t at = 0;
        const Item* it = find(m, page + sizeof(SUB) - 1, &at);
        build_entry(m, it, at, h, sink, user);
    }
    return true;
}

// -------------------- OP_SET --------------------

static void refuse(Plan& p, const char* msg) {
    p.code = 1;
    put(p.msg, msg, 28);
}

static bool target_ok(const std::string& t, Plan& p) {
    if (t.empty()) { refuse(p, "An entry needs a target"); return false; }
    if (t[0] == '@' ? !is_special(pick::A_RUN, t.c_str()) : !pick::accepts(pick::A_RUN, t.c_str())) {
        refuse(p, "Not MZF, M12, DSK or MZQ");
        return false;
    }
    return true;
}

static void write(Plan& p, const std::string& key, const std::string& value) {
    p.write = true;
    p.wsec = "menu";
    p.wkey = key;
    p.wval = value;
}

static bool plan_add(const Menu& m, const char* value, Plan& p) {
    const std::string target = trimmed(value);
    if (m.valid >= MAX_ENTRIES || m.items.size() >= MAX_LISTED) {
        p.code = 1;
        snprintf(p.msg, sizeof(p.msg), "The menu is full: %u entries", MAX_ENTRIES);
        return true;
    }
    if (!target_ok(target, p)) return true;
    if (target.size() + 2 > VALUE_MAX) { refuse(p, "Path too long for the menu"); return true; }
    const std::string name = default_name(target, VALUE_MAX - 1 - target.size());
    // its key: the name's first letter or digit if that is free, else the
    // first free digit, else the first free letter
    char k = (char)toupper((unsigned char)name[0]);
    if (!isalnum((unsigned char)k) || reserved(k) || on_key(m, k, nullptr)) {
        k = 0;
        for (const char* c = "1234567890ABCDEFGHIJKLMNOPQRSTUVWXYZ"; *c && !k; c++)
            if (!reserved(*c) && !on_key(m, *c, nullptr)) k = *c;
        if (!k) { refuse(p, "No key is free"); return true; }
    }
    char key[8];
    snprintf(key, sizeof(key), "key_%c", tolower((unsigned char)k));
    write(p, key, name + "|" + target);
    snprintf(p.msg, sizeof(p.msg), "Added on key %c", k);
    snprintf(p.name, sizeof(p.name), "%s%s", SUB, key);
    p.row = (uint8_t)m.items.size();          // a new key goes to the end of the section
    return true;
}

static bool plan_power(const Menu& m, uint8_t act, const char* value, Plan& p) {
    if (act != ACT_SET && act != ACT_DEFAULT) return false;
    if (m.sram.empty()) { refuse(p, "No SRAM card: see Devices"); return true; }
    if (m.image.size() > 63) { refuse(p, "Too long: edit it on a PC"); return true; }
    std::string v = act == ACT_SET ? trimmed(value) : std::string();
    if (v == "@menu") v.clear();              // the default: the key goes
    if (!v.empty() && (v[0] == '@' ? !is_special(pick::A_MZF, v.c_str()) : !pick::accepts(pick::A_MZF, v.c_str()))) {
        refuse(p, "Pick an MZF or M12 program");
        return true;
    }
    p.write = true;
    p.wsec = m.sram;
    p.wkey = "image";
    p.wval = v;
    strcpy(p.msg, !v.empty() && v[0] != '@' ? "No boot menu after restart!" : "Saved: restart on Config");
    p.find_page = LIST;
    p.find_key = K_POWER;
    return true;
}

// Move up / Move down: the entry's line and its neighbour's trade places in
// the file. Every listed entry takes part - the order is the file's, as
// the list shows it - so a move can change what the menu does with the two:
// which of them is the 13th, which of two on one key is started. The answer
// says so instead of the plain "Now 2nd of 5".
// m is changed to what it will be. Core 1 has ~2 KB of stack and this runs
// under cmdForm, form::plan and plan(): no copy of the menu, no printf, and
// a frame of its own, so that plan()'s does not grow under load().
static bool __attribute__((noinline)) plan_move(Menu& m, size_t at, bool up, Plan& p) {
    const size_t n = m.items.size();
    if (up ? at == 0 : at + 1 >= n) {
        refuse(p, n < 2 ? "It is the only entry" : up ? "It is the first already" : "It is the last already");
        return true;
    }
    const size_t to = up ? at - 1 : at + 1;
    p.wsec = "menu";
    p.move = MV_SWAP;
    p.wkey = m.items[at].key;
    p.wval = m.items[to].key;
    p.row = up ? 3 : 4;                       // the cursor stays on the row: CR again moves on
    // what the menu does with the two, before and after
    const uint8_t was = (m.items[at].shown ? 1 : 0) | (m.items[to].shown ? 2 : 0)
                      | (key_taken(m, m.items[at]) ? 4 : 0) | (key_taken(m, m.items[to]) ? 8 : 0);
    Item& he = m.items[at];
    Item& me = m.items[to];
    me.key.swap(he.key);                      // member by member: a whole Item on the stack is ~90 bytes
    me.name.swap(he.name);
    me.target.swap(he.target);
    std::swap(me.k, he.k);
    std::swap(me.valid, he.valid);
    std::swap(me.counts, he.counts);
    std::swap(me.cut, he.cut);
    mark(m);
    strcpy(p.msg, "Now ");
    char* o = ordinal((unsigned)to + 1, p.msg + 4);
    if ((was & 1) && !me.shown) strcpy(o, ": not shown in menu");
    else if ((was & 2) && !he.shown) { strcpy(o, ": ? is not shown"); o[2] = shown_key(he.k); }
    else if (!(was & 4) && key_taken(m, me)) strcpy(o, ": its key is taken");
    else if (!(was & 8) && key_taken(m, he)) { strcpy(o, ": it takes key ?"); o[15] = shown_key(me.k); }
    else { strcpy(o, " of "); ordinal((unsigned)n, o + 4)[-2] = 0; }   // the count: the ordinal without its suffix
    return true;
}

static bool plan_entry(const Menu& m, const char* page, const Item& it, const char* key, const char* value, Plan& p) {
    if (it.cut) { refuse(p, "Too long: edit it on a PC"); return true; }
    std::string v = trimmed(value);
    if (!strcasecmp(key, "Key")) {
        const char k = v.size() == 1 ? (char)toupper((unsigned char)v[0]) : 0;
        if (!k || !isalnum((unsigned char)k)) { refuse(p, "One key: A-Z or 0-9"); return true; }
        if (k == it.k && it.key.size() == 5) return true;          // as it is
        if (reserved(k)) { refuse(p, "F Q C M S are built-in keys"); return true; }
        if (const Item* o = on_key(m, k, &it)) {
            p.code = 1;
            snprintf(p.msg, sizeof(p.msg), "%c is taken: %.17s", k, o->name.c_str());
            return true;
        }
        char nk[8];
        snprintf(nk, sizeof(nk), "key_%c", tolower((unsigned char)k));
        // its line gets the new key where it stands: the entry keeps its place in the menu
        p.wsec = "menu";
        p.move = MV_RENAME;
        p.wkey = it.key;
        p.wval = nk;
        snprintf(p.msg, sizeof(p.msg), "Saved: it is on key %c now", k);
        return true;                          // this page is gone: the Z80 returns to the list
    }
    if (!strcasecmp(key, "Name")) {
        if (v.empty()) { refuse(p, "It needs a name"); return true; }
        if (v.find('|') != std::string::npos) { refuse(p, "No vertical bar in a name"); return true; }
        if (v.size() > NAME_MAX) { p.code = 1; snprintf(p.msg, sizeof(p.msg), "Too long: %u characters fit", NAME_MAX); return true; }
        if (v.size() + 1 + it.target.size() > VALUE_MAX) {
            p.code = 1;
            snprintf(p.msg, sizeof(p.msg), "Too long: %u fit (long path)", (unsigned)(VALUE_MAX - 1 - it.target.size()));
            return true;
        }
        write(p, it.key, it.valid ? v + "|" + it.target : v);
    } else if (!strcasecmp(key, "Starts")) {
        if (!target_ok(v, p)) return true;
        if (it.name.size() + 1 + v.size() > VALUE_MAX) { refuse(p, "Path too long: shorten name"); return true; }
        write(p, it.key, it.name + "|" + v);
    } else return false;
    strcpy(p.msg, "Saved: the menu shows it");
    p.find_page = page;
    p.find_key = key;
    return true;
}

bool plan(const Ctx& c, const char* page, uint8_t act, const char* key, const char* value, Plan& p) {
    Menu m;
    load(c.ini, m);
    if (!strcmp(page, LIST)) {
        if (!strcmp(key, K_ADD)) return act == ACT_SET && plan_add(m, value, p);
        if (!strcasecmp(key, K_POWER)) return plan_power(m, act, value, p);
        if (strncmp(key, SUB, sizeof(SUB) - 1) || act != ACT_DEFAULT) return false;
        size_t at = 0;
        const Item* it = find(m, key + sizeof(SUB) - 1, &at);
        if (!it) { refuse(p, "It is gone already"); return true; }
        write(p, it->key, "");
        strcpy(p.msg, "Removed from the menu");
        p.row = (uint8_t)at;
        return true;
    }
    size_t at = 0;
    const Item* it = find(m, page + sizeof(SUB) - 1, &at);
    if (!it) return false;
    if (act == ACT_NEXT && (!strcmp(key, K_UP) || !strcmp(key, K_DOWN))) return plan_move(m, at, !strcmp(key, K_UP), p);
    if (act != ACT_SET) return false;
    return plan_entry(m, page, *it, key, value, p);
}

}  // namespace menu_page
}  // namespace form
