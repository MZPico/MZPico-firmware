// See dev_ports.hpp. Pure C++ (no Pico SDK): the unicard host harness and
// the forms test run it unchanged.
#include "dev_ports.hpp"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static const DevPortInfo DEV[INIDEV_COUNT] = {
    { "sramdisk", 2, 3, {0xF8, 0xF9}, {0xF8, 0xF9, 0xFA}, 0, 0, 0x01 },
    { "fdc",      4, 8, {0xD8, 0xD9, 0xDA, 0xDB}, {0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF}, 0, 0, 0 },
    { "qd",       4, 4, {0xF4, 0xF5, 0xF6, 0xF7}, {0xF4, 0xF5, 0xF6, 0xF7}, 0, 0, 0 },
    { "ramdisk",  3, 3, {0xF8, 0xEA, 0xEB}, {0xE9, 0xEA, 0xEB}, 1, 1, 0x01 },
    { "pico_rd",  5, 7, {0x45, 0x46, 0x47, 0x48, 0x49}, {0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x4B}, 0, 0, 0 },
    { "pico_mgr", 2, 2, {0x50, 0x51}, {0x50, 0x51}, 0, 0, 0 },
    { "psg",      0, 1, {}, {0xF2}, 0, 1, 0 },
    { "ctc",      0, 14, {}, {0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xE1, 0xE3, 0xE4, 0xE5, 0xE6, 0xCE}, 2, 1, 0 },
};

int dev_port_count() { return (int)(sizeof(DEV) / sizeof(DEV[0])); }
const DevPortInfo& dev_port_info(int i) { return DEV[i]; }

const DevPortInfo* dev_port_find(const char* type) {
    for (const DevPortInfo& d : DEV) if (!strcmp(d.name, type)) return &d;
    return nullptr;
}

int dev_parse_ports(const char* s, uint8_t* out, int max, int* bad, int* over) {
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

static uint8_t u8(int v) { return static_cast<uint8_t>(v > 255 ? 255 : v); }

void dev_resolve_ports(const DevPortInfo& t, const char* read_ports, const char* write_ports,
                       const char* base_port, DevPorts& p) {
    memset(&p, 0, sizeof(p));
    int bad_r = 0, bad_w = 0, over_r = 0, over_w = 0;
    const int nr = dev_parse_ports(read_ports, p.rd, 16, &bad_r, &over_r);
    const int nw = dev_parse_ports(write_ports, p.wr, 16, &bad_w, &over_w);
    p.bad_r = u8(bad_r); p.bad_w = u8(bad_w);
    p.over_r = u8(over_r); p.over_w = u8(over_w);
    if (nr || nw) {
        // explicit lists: both must match the device, or setPortsList fails
        // and boot halts - for a switched-off device too
        p.nr = static_cast<uint8_t>(nr > 16 ? 16 : nr);
        p.nw = static_cast<uint8_t>(nw > 16 ? 16 : nw);
        p.listed_r = u8(nr); p.listed_w = u8(nw);
        p.halts = nr != t.nread || nw != t.nwrite;
        p.lists = true;
        p.base = p.nw ? p.wr[0] : p.rd[0];
        return;
    }
    p.nr = t.nread;
    p.nw = t.nwrite;
    memcpy(p.rd, t.rd, 16);
    memcpy(p.wr, t.wr, 16);
    p.fixed = t.base_rule == 2;
    p.base = t.nwrite ? t.wr[0] : t.rd[0];
    if (!base_port || !*base_port) return;
    if (p.fixed) { p.base_note = DEV_BASE_IGNORED; return; }
    char* stop = nullptr;
    const unsigned long v = strtoul(base_port, &stop, 0);     // as device_main1
    const uint8_t b = static_cast<uint8_t>(v);
    const char* tail = stop;
    while (*tail == ' ' || *tail == '\t') tail++;
    const uint8_t span = t.nread > t.nwrite ? t.nread : t.nwrite;
    if (stop == base_port || *tail) p.base_note = DEV_BASE_JUNK;
    else if (v > 0xFF) p.base_note = DEV_BASE_OVER;
    else if (b + span - 1 > 0xFF) p.base_note = DEV_BASE_WRAPS;
    for (uint8_t i = 0; i < t.nread; i++) p.rd[i] = static_cast<uint8_t>(b + i);
    for (uint8_t i = 0; i < t.nwrite; i++) p.wr[i] = static_cast<uint8_t>(b + i);
    if (t.base_rule == 1) p.rd[0] = 0xF8;        // RamDisk::applyBasePort
    p.base = b;
    p.moved = true;
}

bool dev_port_share_ok(const DevPortInfo& ta, uint8_t ia, const DevPortInfo& tb, uint8_t ib, bool write) {
    if (write) return false;
    // the strobe bits describe the type's own port order
    return ((ta.rd_side_effect >> ia) & 1) && ((tb.rd_side_effect >> ib) & 1);
}

int dev_ports_collide(const DevPortInfo& ta, const DevPorts& a, const DevPortInfo& tb, const DevPorts& b, uint8_t dirs) {
    if (dirs & DEV_DIR_READ)
        for (uint8_t i = 0; i < a.nr; i++)
            for (uint8_t j = 0; j < b.nr; j++)
                if (a.rd[i] == b.rd[j] && !dev_port_share_ok(ta, i, tb, j, false)) return a.rd[i];
    if (dirs & DEV_DIR_WRITE)
        for (uint8_t i = 0; i < a.nw; i++)
            for (uint8_t j = 0; j < b.nw; j++)
                if (a.wr[i] == b.wr[j] && !dev_port_share_ok(ta, i, tb, j, true)) return a.wr[i];
    return -1;
}
