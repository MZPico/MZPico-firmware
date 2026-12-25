// See ini_check.hpp. Pure C++: no Pico SDK, no FatFS, no iniparser.
#include "ini_check.hpp"
#include "ini_catalog.hpp"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// ---------------------------------------------------------------------
// Rules shared with boot (device.cpp parsePortsList, cow_parse_size)
// ---------------------------------------------------------------------

int ini_parse_ports(const char* s, uint8_t* out, int max, int* bad, int* over) {
    int n = 0;
    if (bad) *bad = 0;
    if (over) *over = 0;
    if (!s) return 0;
    while (*s) {
        const char* end = strchr(s, ',');
        if (!end) end = s + strlen(s);
        while (s < end && isspace(static_cast<unsigned char>(*s))) ++s;
        if (s < end) {
            // strtoul base 0 takes 0x.. hex and plain decimal; it stops at
            // trailing blanks and at the comma
            char* stop = nullptr;
            const unsigned long num = strtoul(s, &stop, 0);
            if (num <= 0xFF) {
                if (n < max) out[n] = static_cast<uint8_t>(num);
                n++;
            } else if (over) ++*over;
            if (bad) {
                const char* t = stop;
                while (t < end && isspace(static_cast<unsigned char>(*t))) ++t;
                if (stop == s || t < end) ++*bad;
            }
        }
        s = *end ? end + 1 : end;
    }
    return n;
}

uint32_t ini_parse_size(const char* s, bool* junk) {
    if (junk) *junk = false;
    if (!s || !*s) return 0;
    char* end = nullptr;
    unsigned long v = strtoul(s, &end, 0);
    if (junk && end == s) *junk = true;
    while (end && *end == ' ') end++;
    if (end && (*end == 'k' || *end == 'K')) { v <<= 10; end++; }
    else if (end && (*end == 'm' || *end == 'M')) { v <<= 20; end++; }
    if (junk && end) {
        // "512K", "512 KB", "1M": anything else after the number is junk
        if (*end == 'b' || *end == 'B') end++;
        while (*end == ' ') end++;
        if (*end) *junk = true;
    }
    return static_cast<uint32_t>(v);
}

// ---------------------------------------------------------------------
// Device types: ports as the classes declare them (getReadPorts,
// getWritePorts, applyBasePort). ini_check_env.cpp static_asserts the
// counts and bases against the device headers.
// ---------------------------------------------------------------------

static const IniDevPorts DEV[INIDEV_COUNT] = {
    { "sramdisk", 2, 3, {0xF8, 0xF9}, {0xF8, 0xF9, 0xFA}, 0, 0, 0x01 },
    { "fdc",      4, 8, {0xD8, 0xD9, 0xDA, 0xDB}, {0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF}, 0, 0, 0 },
    { "qd",       4, 4, {0xF4, 0xF5, 0xF6, 0xF7}, {0xF4, 0xF5, 0xF6, 0xF7}, 0, 0, 0 },
    { "ramdisk",  3, 3, {0xF8, 0xEA, 0xEB}, {0xE9, 0xEA, 0xEB}, 1, 1, 0x01 },
    { "pico_rd",  5, 7, {0x45, 0x46, 0x47, 0x48, 0x49}, {0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x4B}, 0, 0, 0 },
    { "pico_mgr", 2, 2, {0x50, 0x51}, {0x50, 0x51}, 0, 0, 0 },
    { "psg",      0, 1, {}, {0xF2}, 0, 1, 0 },
    { "ctc",      0, 14, {}, {0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xE1, 0xE3, 0xE4, 0xE5, 0xE6, 0xCE}, 2, 1, 0 },
};

const IniDevPorts& ini_dev_ports(IniDevType t) { return DEV[t]; }

namespace {

constexpr int MAX_SEC = 48;
constexpr int MAX_PAIRS = 24;
constexpr size_t MAX_LINE = 1000;        // iniparser: ASCIILINESZ 1024
constexpr uint32_t MALLOC_OVERHEAD = 8;
// A directory mounted as a floppy (CLAUDE.md, fdc_dir_source.cpp)
constexpr uint32_t FDC_DIR_BASIC = 10 * 1024, FDC_DIR_CPM = 16 * 1024;
// What the model does not count: strings, FIL objects, the [menu] copy,
// fragmentation, the WiFi stack's own allocations. Inside this distance
// from the limit the verdict is "may", beyond it "will"
constexpr uint32_t RAM_MARGIN = 8 * 1024;

struct Ent { uint8_t sec; char* key; char* val; };

struct Sec {
    char* name;
    int8_t type;         // IniDevType, -1 = no device
    bool enabled;        // enabled= (default on)
    bool runs;           // supported here, enabled, not refused so far
};

struct Ctx {
    const IniCheckEnv* env;
    IniCheckRecord* out;
    int max, n, more;
    Ent* ent;
    int nent;
    Sec sec[MAX_SEC];
    int nsec;
    uint8_t rl[256][2], wl[256][2];      // listeners: section index + 1
    uint8_t strobe[32];                  // bit per port: its first read listener is a strobe
    IniCheckRecord tmp;
    struct { uint8_t a, b, dir; } pair[MAX_PAIRS];
    int npair;
    uint32_t avail;                      // RAM model: what the next device finds
    char a[29], b[29];                   // the next record's two lines
    uint8_t rp[16], wp[16];              // the section's ports (kept off the stack)
};

bool is_ws(char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\v' || ch == '\f'; }

void line(char* dst, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void line(char* dst, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(dst, 29, fmt, ap);
    va_end(ap);
}

// Adds the record whose lines are in c.a / c.b. A full list keeps its
// errors: an error pushes out the last warning.
void add(Ctx& c, uint8_t sev, uint8_t code, const char* sec, const char* key) {
    IniCheckRecord* r = nullptr;
    const int room = c.max - 1;          // the last slot is INICHK_MORE's
    if (c.n < room) r = &c.out[c.n++];
    else {
        c.more++;
        if (sev == INICHK_ERROR)
            for (int i = c.n - 1; i >= 0 && !r; i--)
                if (c.out[i].severity != INICHK_ERROR) r = &c.out[i];
    }
    if (r) {
        memset(r, 0, sizeof(*r));
        r->severity = sev;
        r->code = code;
        if (sec) strncpy(r->section, sec, sizeof(r->section) - 1);
        if (key) strncpy(r->key, key, sizeof(r->key) - 1);
        strncpy(r->line1, c.a, sizeof(r->line1) - 1);
        strncpy(r->line2, c.b, sizeof(r->line2) - 1);
    }
    c.a[0] = c.b[0] = 0;
}

// ---- the text, read the way iniparser_load reads it ----

// One logical line [lb, le): trailing blanks cut, "\" continuations joined
// in place (iniparser reads the next line over the backslash)
bool next_line(char*& p, char* end, char*& lb, char*& le, int& lineno) {
    if (p >= end) return false;
    lb = p;
    char* nl = static_cast<char*>(memchr(p, '\n', end - p));
    le = nl ? nl : end;
    p = nl ? nl + 1 : end;
    lineno++;
    for (;;) {
        while (le > lb && is_ws(le[-1])) le--;
        if (!(le > lb && le[-1] == '\\' && p < end)) break;
        char* nb = p;
        nl = static_cast<char*>(memchr(p, '\n', end - p));
        char* ne = nl ? nl : end;
        p = nl ? nl + 1 : end;
        lineno++;
        memmove(le - 1, nb, ne - nb);
        le = le - 1 + (ne - nb);
    }
    return true;
}

int intern_section(Ctx& c, char* name) {
    for (int i = 0; i < c.nsec; i++)
        if (!strcmp(c.sec[i].name, name)) return i;
    if (c.nsec >= MAX_SEC) return -1;    // beyond any real file: not checked
    c.sec[c.nsec].name = name;
    c.sec[c.nsec].type = -1;
    return c.nsec++;
}

// 0, INI_CHECK_NO_MEMORY or INI_CHECK_SYNTAX
int parse(Ctx& c, char* text, size_t len, int* bad_line, bool* too_long) {
    size_t lines = 1;
    for (size_t i = 0; i < len; i++) if (text[i] == '\n') lines++;
    c.ent = static_cast<Ent*>(malloc(lines * sizeof(Ent)));
    if (!c.ent) return INI_CHECK_NO_MEMORY;

    char* p = text;
    char* const end = text + len;
    char *lb, *le;
    int lineno = 0, cur = -1;
    while (next_line(p, end, lb, le, lineno)) {
        const bool last_no_newline = (p == end) && (len == 0 || text[len - 1] != '\n');
        if (static_cast<size_t>(le - lb) > MAX_LINE) {
            if (bad_line) *bad_line = lineno;
            if (too_long) *too_long = true;
            return INI_CHECK_SYNTAX;
        }
        // iniparser skips a last line of one character without a newline
        const bool tiny_tail = last_no_newline && (le - lb) <= 1;
        while (lb < le && is_ws(*lb)) lb++;
        if (lb == le || *lb == '#' || *lb == ';' || tiny_tail) continue;
        if (*lb == '[' && le[-1] == ']') {
            char* nb = lb + 1;
            char* ne = le - 1;
            while (nb < ne && is_ws(*nb)) nb++;
            while (ne > nb && is_ws(ne[-1])) ne--;
            *ne = 0;
            for (char* q = nb; q < ne; q++) *q = static_cast<char>(tolower(static_cast<unsigned char>(*q)));
            cur = intern_section(c, nb);
            continue;
        }
        char* eq = static_cast<char*>(memchr(lb, '=', le - lb));
        if (!eq || eq == lb) {           // iniparser: syntax error, the file is refused
            if (bad_line) *bad_line = lineno;
            if (too_long) *too_long = false;
            return INI_CHECK_SYNTAX;
        }
        char* ke = eq;
        while (ke > lb && is_ws(ke[-1])) ke--;
        char* v = eq + 1;
        while (v < le && is_ws(*v)) v++;
        *ke = 0;
        for (char* q = lb; q < ke; q++) *q = static_cast<char>(tolower(static_cast<unsigned char>(*q)));
        if ((*v == '"' || *v == '\'') && v + 1 < le) {
            // quoted: backslash escapes, ends at the closing quote
            const char quote = *v;
            char* d = v;
            bool esc = false;
            for (char* q = v + 1; q < le; q++) {
                if (!esc && *q == '\\') { esc = true; continue; }
                if (!esc && *q == quote) break;
                esc = false;
                *d++ = *q;
            }
            *d = 0;
        } else {
            char* ve = v;
            while (ve < le && *ve != ';' && *ve != '#') ve++;
            while (ve > v && is_ws(ve[-1])) ve--;
            *ve = 0;                     // ve <= le <= text + len: writable
            if (!strcmp(v, "\"\"") || !strcmp(v, "''")) *v = 0;
        }
        if (cur < 0) continue;           // before the first section / past MAX_SEC
        c.ent[c.nent].sec = static_cast<uint8_t>(cur);
        c.ent[c.nent].key = lb;
        c.ent[c.nent].val = v;
        c.nent++;
    }
    return 0;
}

// The value boot gets: the last definition, or nullptr
const char* get(const Ctx& c, int sec, const char* key) {
    for (int i = c.nent - 1; i >= 0; i--)
        if (c.ent[i].sec == sec && !strcmp(c.ent[i].key, key)) return c.ent[i].val;
    return nullptr;
}

const char* get_str(const Ctx& c, int sec, const char* key, const char* dflt) {
    const char* v = get(c, sec, key);
    return v ? v : dflt;
}

// iniparser_getboolean: the first character decides
int bool_of(const char* v) {
    const char ch = v ? v[0] : 0;
    if (ch == 'y' || ch == 'Y' || ch == '1' || ch == 't' || ch == 'T') return 1;
    if (ch == 'n' || ch == 'N' || ch == '0' || ch == 'f' || ch == 'F') return 0;
    return -1;
}

bool get_bool(const Ctx& c, int sec, const char* key, bool dflt) {
    const int b = bool_of(get(c, sec, key));
    return b < 0 ? dflt : b != 0;
}

bool has_prefix(const char* s, const char* prefix) { return strncasecmp(s, prefix, strlen(prefix)) == 0; }

// INI_STAT_* for a path on the card, 100 for one that cannot be judged
// here (relative: boot and Settings may differ in the current directory)
constexpr int STAT_UNKNOWN = 100;
int path_stat(const Ctx& c, const char* path, uint32_t* size) {
    *size = 0;
    if (has_prefix(path, "cloud:")) return INI_STAT_NO_VOLUME;   // WiFi is not up at boot
    if (!has_prefix(path, "sd:") && !has_prefix(path, "flash:")) return STAT_UNKNOWN;
    if (!c.env->stat) return STAT_UNKNOWN;
    return c.env->stat(c.env->ctx, path, size);
}

// A path that cannot hold an image at all: the volume is not there, or
// its folder is missing (boot cannot create the file). True = reported.
bool unusable_path(Ctx& c, int st, const char* path, const char* sec, const char* key, const char* effect) {
    if (st == INI_STAT_NO_VOLUME) {
        if (has_prefix(path, "cloud:")) line(c.a, "cloud:/ cannot hold images");
        else line(c.a, "%s is not available", has_prefix(path, "sd:") ? "sd:/" : "flash:/");
    } else if (st == INI_STAT_NO_DIR) line(c.a, "Folder not found");
    else return false;
    line(c.b, "%s", effect);
    add(c, INICHK_WARNING, INICHK_PATH, sec, key);
    return true;
}

// ---- RAM model: the heap as device k finds it at boot ----

void ram_take(Ctx& c, int si, uint32_t buffers) {
    if (!c.env->heap_total) return;
    const Sec& s = c.sec[si];
    const uint32_t obj = c.env->obj_size[s.type] + MALLOC_OVERHEAD;
    const uint32_t need = obj + buffers;
    // A few KB more or less is below what the model can tell: only the
    // big allocations get a verdict, the small ones are just counted
    if (need < RAM_MARGIN / 2) {
        c.avail -= need < c.avail ? need : c.avail;
        return;
    }
    if (need > c.avail + RAM_MARGIN || need + RAM_MARGIN > c.avail) {
        const bool sure = need > c.avail + RAM_MARGIN;
        line(c.a, "Needs %lu KB, %lu KB free", static_cast<unsigned long>((need + 1023) >> 10),
             static_cast<unsigned long>(c.avail >> 10));
        line(c.b, sure ? "it will be skipped (no RAM)" : "it may be skipped (no RAM)");
        add(c, INICHK_WARNING, INICHK_RAM, s.name, "");
        // skipped: its buffers are not taken, the object stays
        const uint32_t used = sure ? obj : need;
        c.avail -= used < c.avail ? used : c.avail;
        return;
    }
    c.avail -= need;
}

// ---- ports ----

void listen(Ctx& c, int si, uint8_t port, bool write, uint8_t idx) {
    uint8_t* L = write ? c.wl[port] : c.rl[port];
    const Sec& s = c.sec[si];
    const uint8_t me = static_cast<uint8_t>(si + 1);
    if (L[0] == me || L[1] == me) return;        // the device lists the port twice
    // pico_mgr is the menu and Settings: losing one of its ports loses them
    const uint8_t sev = s.type == INIDEV_PICO_MGR ? INICHK_ERROR : INICHK_WARNING;
    const bool strobe = !write && ((DEV[s.type].rd_side_effect >> idx) & 1);
    if (!L[0]) {
        L[0] = me;
        if (strobe) c.strobe[port >> 3] |= static_cast<uint8_t>(1u << (port & 7));
        return;
    }
    const Sec& first = c.sec[L[0] - 1];
    if (L[1]) {
        // MAX_DEVICES_PER_PORT: listenPorts drops the third without a word
        for (int i = 0; i < c.npair; i++)
            if (c.pair[i].a == me && c.pair[i].dir == 2) return;
        if (c.npair < MAX_PAIRS) { c.pair[c.npair].a = me; c.pair[c.npair].b = 0; c.pair[c.npair].dir = 2; c.npair++; }
        line(c.a, "Port %02X full: not wired", port);
        line(c.b, "has %s, %s", first.name, c.sec[L[1] - 1].name);
        add(c, sev, INICHK_PORT_FULL, s.name, "");
        return;
    }
    L[1] = me;
    // Two reset strobes on one port (sramdisk and ramdisk on 0xF8) is the
    // intended sharing: neither returns data
    if (!write && strobe && ((c.strobe[port >> 3] >> (port & 7)) & 1)) return;
    for (int i = 0; i < c.npair; i++)
        if (c.pair[i].a == me && c.pair[i].b == L[0] && c.pair[i].dir == (write ? 1 : 0)) return;
    if (c.npair < MAX_PAIRS) { c.pair[c.npair].a = me; c.pair[c.npair].b = L[0]; c.pair[c.npair].dir = write ? 1 : 0; c.npair++; }
    if (write) {
        line(c.a, "Port %02X: writes also go", port);
        line(c.b, "to %s", first.name);
    } else {
        line(c.a, "Port %02X: %s answers", port, first.name);
        line(c.b, "reads, this device cannot");
    }
    add(c, sev, INICHK_PORT_SHARED, s.name, "");
}

// device_main1's port resolution for one section. False: boot halts here.
bool resolve_ports(Ctx& c, int si, uint8_t* rp, uint8_t* wp) {
    const Sec& s = c.sec[si];
    const IniDevPorts& t = DEV[s.type];
    int bad = 0, over = 0;
    const int nr = ini_parse_ports(get_str(c, si, "read_ports", ""), rp, 16, &bad, &over);
    int bad_w = 0, over_w = 0;
    const int nw = ini_parse_ports(get_str(c, si, "write_ports", ""), wp, 16, &bad_w, &over_w);
    if (bad || bad_w) {
        line(c.a, "Not a number in the list");
        line(c.b, "it counts as port 00");
        add(c, INICHK_WARNING, INICHK_PORT_VALUE, s.name, bad ? "read_ports" : "write_ports");
    }
    if (over || over_w) {
        line(c.a, "Port above FF in the list");
        line(c.b, "it is left out");
        add(c, INICHK_WARNING, INICHK_PORT_VALUE, s.name, over ? "read_ports" : "write_ports");
    }
    const char* base = get_str(c, si, "base_port", "");
    if (nr || nw) {
        // explicit lists: both must match the device, or setPortsList
        // fails and boot halts - for a switched-off device too
        if (nr != t.nread || nw != t.nwrite) {
            const bool rd = nr != t.nread;
            line(c.a, "Needs %u ports, has %d", rd ? t.nread : t.nwrite, rd ? nr : nw);
            line(c.b, "the card will not start");
            add(c, INICHK_ERROR, INICHK_PORT_COUNT, s.name, rd ? "read_ports" : "write_ports");
            return false;
        }
        return true;
    }
    memcpy(rp, t.rd, 16);
    memcpy(wp, t.wr, 16);
    if (!*base) return true;
    if (t.base_rule == 2) {
        line(c.a, "This device has fixed ports");
        line(c.b, "base_port is ignored");
        add(c, INICHK_WARNING, INICHK_PORT_VALUE, s.name, "base_port");
        return true;
    }
    char* stop = nullptr;
    const unsigned long v = strtoul(base, &stop, 0);
    const uint8_t b = static_cast<uint8_t>(v);
    const char* tail = stop;
    while (*tail == ' ' || *tail == '\t') tail++;
    const uint8_t span = t.nread > t.nwrite ? t.nread : t.nwrite;
    if (stop == base || *tail) {
        line(c.a, "Not a port number");
        line(c.b, "port %02X is used", b);
        add(c, INICHK_WARNING, INICHK_PORT_VALUE, s.name, "base_port");
    } else if (v > 0xFF) {
        line(c.a, "Port above FF");
        line(c.b, "port %02X is used", b);
        add(c, INICHK_WARNING, INICHK_PORT_VALUE, s.name, "base_port");
    } else if (b + span - 1 > 0xFF) {
        line(c.a, "Its %u ports pass FF", span);
        line(c.b, "they wrap around to 00");
        add(c, INICHK_WARNING, INICHK_PORT_VALUE, s.name, "base_port");
    }
    for (uint8_t i = 0; i < t.nread; i++) rp[i] = static_cast<uint8_t>(b + i);
    for (uint8_t i = 0; i < t.nwrite; i++) wp[i] = static_cast<uint8_t>(b + i);
    if (t.base_rule == 1) rp[0] = 0xF8;          // RamDisk::applyBasePort
    return true;
}

// ---- values, by the key catalog ----

bool choice_ok(const char* choices, const char* v) {
    const size_t n = strlen(v);
    for (const char* p = choices; *p; ) {
        const char* e = strchr(p, '|');
        const size_t l = e ? static_cast<size_t>(e - p) : strlen(p);
        if (l == n && !strncasecmp(p, v, n)) return true;
        if (!e) break;
        p = e + 1;
    }
    return false;
}

void check_values(Ctx& c, int si) {
    const Sec& s = c.sec[si];
    const char* type = DEV[s.type].name;
    for (int i = 0; i < c.nent; i++) {
        const Ent& e = c.ent[i];
        if (e.sec != si || get(c, si, e.key) != e.val) continue;   // an earlier definition
        if (!strcmp(e.key, "base_port") || !strcmp(e.key, "read_ports") || !strcmp(e.key, "write_ports"))
            continue;                                              // resolve_ports
        const IniKey* k = nullptr;
        if (!strcmp(e.key, "enabled")) {
            if (*e.val && bool_of(e.val) < 0) {
                line(c.a, "Not yes or no");
                line(c.b, "the device stays on");
                add(c, INICHK_WARNING, INICHK_VALUE, s.name, e.key);
            }
            continue;
        }
        for (int j = 0; (k = ini_key_for(type, j)) != nullptr; j++)
            if (!strcmp(k->key, e.key)) break;
        if (!k) {
            line(c.a, "Unknown key");
            line(c.b, "it is ignored");
            add(c, INICHK_WARNING, INICHK_UNKNOWN_KEY, s.name, e.key);
            continue;
        }
        if (!*e.val) continue;           // empty: the default (image= is judged by the device)
        if (k->type == INI_BOOL) {
            if (bool_of(e.val) < 0) {
                line(c.a, "Not yes or no");
                line(c.b, "the default is used");
                add(c, INICHK_WARNING, INICHK_VALUE, s.name, e.key);
            }
        } else if (k->type == INI_INT) {
            char* stop = nullptr;
            const long v = strtol(e.val, &stop, 0);                // iniparser_getint
            while (*stop == ' ' || *stop == '\t') stop++;
            if (stop == e.val || *stop) {
                line(c.a, "Not a number");
                line(c.b, "it is read as %ld", v);
                add(c, INICHK_WARNING, INICHK_VALUE, s.name, e.key);
            } else if (v < k->min || v > k->max) {
                line(c.a, "Out of range");
                line(c.b, "%ld to %ld", static_cast<long>(k->min), static_cast<long>(k->max));
                add(c, INICHK_WARNING, INICHK_VALUE, s.name, e.key);
            }
        } else if (k->type == INI_CHOICE) {
            // learn also takes the usual on/off words (cow_disk.cpp)
            const bool word = !strcmp(e.key, "learn") &&
                (choice_ok("1|0|yes|no|on|off", e.val));
            if (!word && !choice_ok(k->choices, e.val)) {
                line(c.a, "Unknown choice");
                line(c.b, "the default is used");
                add(c, INICHK_WARNING, INICHK_VALUE, s.name, e.key);
            }
        } else if (!strcmp(e.key, "size") && k->type == INI_STRING) {
            bool junk = false;
            ini_parse_size(e.val, &junk);
            if (junk) {
                line(c.a, "Not a size");
                line(c.b, "use bytes, or 512K, 1M");
                add(c, INICHK_WARNING, INICHK_VALUE, s.name, e.key);
            }
        }
    }
}

// ---- the devices' readConfig, without the devices ----

uint32_t file_source(const Ctx& c, uint32_t cache) {
    return c.env->file_source_size + cache + 2 * MALLOC_OVERHEAD;
}

void check_sramdisk(Ctx& c, int si, bool& boots) {
    const Sec& s = c.sec[si];
    const char* image = get_str(c, si, "image", "@menu");
    const bool in_ram = get_bool(c, si, "in_ram", false);
    uint32_t buffers = 0;
    if (get_bool(c, si, "allow_boot", true)) boots = true;
    if (!*image) {
        // SRamDisk::readConfig creates no byte source, and its port
        // handlers use it unchecked: the ROM's first probe of 0xF8 ends
        // the card's bus service
        line(c.a, "image= is empty");
        line(c.b, "the card will not work");
        add(c, INICHK_ERROR, INICHK_NO_IMAGE, s.name, "image");
    } else if (!strcmp(image, "@menu") || !strcmp(image, "@explorer")) {
        if (in_ram) buffers = (image[1] == 'm' ? c.env->menu_size : c.env->explorer_size) + MALLOC_OVERHEAD;
    } else if (image[0] == '@') {
        line(c.a, "Only @menu or @explorer");
        line(c.b, "nothing boots from it");
        add(c, INICHK_WARNING, INICHK_PATH, s.name, "image");
    } else {
        uint32_t size;
        const int st = path_stat(c, image, &size);
        if (!unusable_path(c, st, image, s.name, "image", "nothing boots from it") &&
            (st == INI_STAT_MISSING || st == INI_STAT_DIR)) {
            line(c.a, st == INI_STAT_DIR ? "The image is a folder" : "Image not found");
            line(c.b, "nothing boots from it");
            add(c, INICHK_WARNING, INICHK_PATH, s.name, "image");
        }
        buffers = file_source(c, 128);
    }
    ram_take(c, si, buffers);
}

void check_fdc(Ctx& c, int si) {
    const Sec& s = c.sec[si];
    uint32_t buffers = 0;
    const char* dir_of[4] = {};
    for (int d = 0; d < 4; d++) {
        char key[] = "image_disk1";
        key[10] = static_cast<char>('1' + d);
        char* image = const_cast<char*>(get_str(c, si, key, ""));   // "" or our own text
        if (!*image) continue;
        // FDCDevice::setDriveContent: trailing slashes do not count
        for (size_t l = strlen(image); l > 1 && image[l - 1] == '/' && image[l - 2] != ':'; l--) image[l - 1] = 0;
        uint32_t size;
        const int st = path_stat(c, image, &size);
        if (unusable_path(c, st, image, s.name, key, "the drive stays empty")) continue;
        if (st != INI_STAT_DIR) {        // a missing image is created empty (to be formatted)
            buffers += file_source(c, 512);
            continue;
        }
        bool twice = false;
        for (int j = 0; j < d; j++) {
            if (!dir_of[j]) continue;
            if (!strcmp(dir_of[j], image)) {
                line(c.a, "Same folder as drive %d", j + 1);
                line(c.b, "the drive stays empty");
                add(c, INICHK_WARNING, INICHK_PATH, s.name, key);
                twice = true;
                break;
            }
        }
        if (twice) continue;
        dir_of[d] = image;
        char fs_key[] = "fs_disk1";
        fs_key[7] = static_cast<char>('1' + d);
        const char fs = get_str(c, si, fs_key, "auto")[0];
        // auto picks by the folder's contents: the larger of the two here
        buffers += (fs == 'b' || fs == 'B') ? FDC_DIR_BASIC : FDC_DIR_CPM;
    }
    ram_take(c, si, buffers);
}

void check_qd(Ctx& c, int si) {
    const Sec& s = c.sec[si];
    const char* image = get_str(c, si, "image", "");
    uint32_t buffers = 0;
    if (*image) {
        uint32_t size;
        const int st = path_stat(c, image, &size);
        if (!unusable_path(c, st, image, s.name, "image", "the drive stays empty")) {
            if (st == INI_STAT_MISSING) {    // QDDevice::open: no file, no disk
                line(c.a, "Image not found");
                line(c.b, "the drive stays empty");
                add(c, INICHK_WARNING, INICHK_PATH, s.name, "image");
            } else buffers = file_source(c, 128);   // a folder's file table is not modelled
        }
    }
    ram_take(c, si, buffers);
}

// [ramdisk] and [pico_rd]. cow_taken: a mode=cow disk already runs.
void check_ramdisk(Ctx& c, int si, bool& cow_taken) {
    Sec& s = c.sec[si];
    const bool paged = s.type == INIDEV_RAMDISK;
    const char* image = get_str(c, si, "image", "");
    uint32_t size = ini_parse_size(get_str(c, si, "size", ""));
    uint32_t fsize = 0;
    const int st = *image ? path_stat(c, image, &fsize) : STAT_UNKNOWN;
    if (!strcasecmp(get_str(c, si, "mode", ""), "cow")) {
        // CowDisk::open: any failure skips the device
        const char* why = nullptr;
        const int learn = [&] {
            const char* lv = get_str(c, si, "learn", "");
            if (choice_ok("true|1|yes|on|frozen", lv)) return 1;
            if (choice_ok("false|0|no|off", lv)) return 0;
            return -1;
        }();
        if (cow_taken) why = "Only one mode=cow disk";
        else if (!*image || !has_prefix(image, "flash:")) why = "mode=cow needs flash:/ image";
        else if (st == INI_STAT_NO_DIR) why = "Folder not found";
        else if (st == INI_STAT_MISSING && learn == 0) why = "Image not found (learn=off)";
        if (why) {
            line(c.a, "%s", why);
            line(c.b, "the device is skipped");
            add(c, INICHK_WARNING, INICHK_COW, s.name, cow_taken ? "mode" : "image");
            s.runs = false;
            ram_take(c, si, 0);
            return;
        }
        cow_taken = true;
        // CowStore::ramBytes: the pool, 6 bytes a slot, 2 a sector, 1 a KB
        long pool = strtol(get_str(c, si, "cow_pool", "72"), nullptr, 0);
        if (pool < 1) pool = 1;
        if (pool > 255) pool = 255;
        uint32_t disk = size ? ((size + 0xffff) & 0xffff0000u) : (st == INI_STAT_FILE && fsize ? fsize : 65536);
        ram_take(c, si, static_cast<uint32_t>(pool) * 1030u + disk / 256 + disk / 1024 + 1024);
        return;
    }
    if (*image && unusable_path(c, st, image, s.name, "image", "the device is skipped")) {
        s.runs = false;
        ram_take(c, si, 0);
        return;
    }
    if (paged) size = size ? ((size + 0xffff) & 0xffff0000u) : 65536;
    if (!*image) {
        if (!size) size = 65536;
        ram_take(c, si, size + MALLOC_OVERHEAD);     // the whole disk in RAM
        return;
    }
    if (!paged && !size && (st == INI_STAT_MISSING || (st == INI_STAT_FILE && !fsize))) {
        // PicoRD::readConfig: nothing gives the disk a size
        line(c.a, "Empty image and no size=");
        line(c.b, "the device is skipped");
        add(c, INICHK_WARNING, INICHK_PATH, s.name, "image");
        s.runs = false;
        ram_take(c, si, 0);
        return;
    }
    if (st == INI_STAT_DIR) {
        line(c.a, "The image is a folder");
        line(c.b, "the device is skipped");
        add(c, INICHK_WARNING, INICHK_PATH, s.name, "image");
        s.runs = false;
        ram_take(c, si, 0);
        return;
    }
    ram_take(c, si, file_source(c, 128));
}

int type_of(const char* name, size_t n) {
    for (int t = 0; t < INIDEV_COUNT; t++)
        if (strlen(DEV[t].name) == n && !strncmp(DEV[t].name, name, n)) return t;
    return -1;
}

void check(Ctx& c, size_t text_len) {
    const IniCheckEnv& env = *c.env;
    if (env.heap_total) {
        // before the first device: the snoop rings, and the dictionary
        // iniparser holds during device creation (its tables + the strings)
        const uint32_t taken = env.heap_fixed + 2048 + static_cast<uint32_t>(text_len);
        c.avail = env.heap_total > taken ? env.heap_total - taken : 0;
    }
    bool boots = false, cow_taken = false, mgr = false, mgr_off = false;
    uint8_t* const rp = c.rp;
    uint8_t* const wp = c.wp;

    for (int si = 0; si < c.nsec; si++) {
        Sec& s = c.sec[si];
        if (!strcmp(s.name, "menu") || !strcmp(s.name, "explorer")) continue;
        // device type = the name without trailing digits (stripTrailingNumbers)
        size_t n = strlen(s.name);
        while (n && isdigit(static_cast<unsigned char>(s.name[n - 1]))) n--;
        const int t = type_of(s.name, n);
        if (t < 0) {
            // [cloud] and [clock] are read by key, not as devices
            if (!strcmp(s.name, "cloud") || !strcmp(s.name, "clock")) continue;
            line(c.a, "Unknown device type");
            line(c.b, "the section is skipped");
            // "fdc_b", "psg-left": only digits may follow the type
            for (int k = 0; k < INIDEV_COUNT; k++)
                if (!strncmp(s.name, DEV[k].name, strlen(DEV[k].name))) {
                    line(c.b, "did you mean [%s2]?", DEV[k].name);
                    break;
                }
            add(c, INICHK_WARNING, INICHK_UNKNOWN_TYPE, s.name, "");
            continue;
        }
        s.type = static_cast<int8_t>(t);
        s.enabled = get_bool(c, si, "enabled", true);
        if (DEV[t].deluxe_only && !env.deluxe) {
            // Skipped before its ports are read: nothing else in it matters.
            // The default ini carries bare [psg] and [ctc] sections for
            // every board: those say nothing about what the user expects
            bool keys = false;
            for (int i = 0; i < c.nent && !keys; i++) keys = c.ent[i].sec == si;
            if (!keys && (t == INIDEV_PSG || t == INIDEV_CTC)) continue;
            line(c.a, "Needs the Deluxe board");
            line(c.b, "the device is skipped");
            add(c, INICHK_WARNING, INICHK_BOARD, s.name, "");
            continue;
        }
        const bool ports_ok = resolve_ports(c, si, rp, wp);
        check_values(c, si);
        if (t == INIDEV_PICO_MGR && !s.enabled) mgr_off = true;
        if (!s.enabled || !ports_ok) continue;
        s.runs = true;
        // setPortsList -> listenPorts: reads first, then writes
        for (uint8_t i = 0; i < DEV[t].nread; i++) listen(c, si, rp[i], false, i);
        for (uint8_t i = 0; i < DEV[t].nwrite; i++) listen(c, si, wp[i], true, i);
        switch (t) {
        case INIDEV_SRAMDISK: check_sramdisk(c, si, boots); break;
        case INIDEV_FDC:      check_fdc(c, si); break;
        case INIDEV_QD:       check_qd(c, si); break;
        case INIDEV_RAMDISK:
        case INIDEV_PICO_RD:  check_ramdisk(c, si, cow_taken); break;
        default:              ram_take(c, si, 0); break;
        }
        if (t == INIDEV_PICO_MGR && s.runs) mgr = true;
    }

    if (!mgr) {
        line(c.a, mgr_off ? "[pico_mgr] is switched off" : "No [pico_mgr] device");
        line(c.b, "no menu and no Settings");
        add(c, INICHK_ERROR, INICHK_NO_MGR, "pico_mgr", mgr_off ? "enabled" : "");
    }
    if (!boots) {
        line(c.a, "No SRAM card to boot from");
        line(c.b, "the menu will not start");
        add(c, INICHK_WARNING, INICHK_NO_BOOT, "sramdisk", "");
    }
}

} // namespace

int ini_check(char* text, size_t len, const IniCheckEnv& env,
              IniCheckRecord* out, int max, int* bad_line, bool* too_long) {
    if (max < 2) return 0;
    Ctx* c = static_cast<Ctx*>(calloc(1, sizeof(Ctx)));
    if (!c) return INI_CHECK_NO_MEMORY;
    c->env = &env;
    c->out = out;
    c->max = max;
    text[len] = 0;
    int r = parse(*c, text, len, bad_line, too_long);
    if (r == 0) {
        check(*c, len);
        if (c->more) {
            // errors that replaced warnings still count as not shown
            line(c->a, "%d more problems", c->more);
            line(c->b, "are not shown");
            IniCheckRecord& m = out[c->n++];
            memset(&m, 0, sizeof(m));
            m.severity = INICHK_WARNING;
            m.code = INICHK_MORE;
            strncpy(m.line1, c->a, sizeof(m.line1) - 1);
            strncpy(m.line2, c->b, sizeof(m.line2) - 1);
        }
        // errors first, each group in the file's order
        int e = 0;
        for (int i = 0; i < c->n; i++) {
            if (out[i].severity != INICHK_ERROR) continue;
            if (i != e) {
                c->tmp = out[i];
                memmove(&out[e + 1], &out[e], static_cast<size_t>(i - e) * sizeof(IniCheckRecord));
                out[e] = c->tmp;
            }
            e++;
        }
        r = c->n;
    }
    free(c->ent);
    free(c);
    return r;
}
