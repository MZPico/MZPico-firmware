// See dev_ports.hpp. Pure C++ (no Pico SDK): the unicard host harness and
// the forms test run it unchanged.
#include "dev_ports.hpp"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static const DevPortInfo DEV[] = {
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

int dev_parse_ports(const char* s, uint8_t* out, int max) {
    int n = 0;
    if (!s) return 0;
    while (*s) {
        const char* end = strchr(s, ',');
        if (!end) end = s + strlen(s);
        while (s < end && isspace(static_cast<unsigned char>(*s))) ++s;
        if (s < end) {
            const unsigned long num = strtoul(s, nullptr, 0);
            if (num <= 0xFF) {
                if (n < max) out[n] = static_cast<uint8_t>(num);
                n++;
            }
        }
        s = *end ? end + 1 : end;
    }
    return n;
}

void dev_resolve_ports(const DevPortInfo& t, const char* read_ports, const char* write_ports,
                       const char* base_port, DevPorts& p) {
    memset(&p, 0, sizeof(p));
    const int nr = dev_parse_ports(read_ports, p.rd, 16);
    const int nw = dev_parse_ports(write_ports, p.wr, 16);
    if (nr || nw) {
        // (a count that does not match the device halts boot: the ini check's business)
        p.nr = static_cast<uint8_t>(nr > 16 ? 16 : nr);
        p.nw = static_cast<uint8_t>(nw > 16 ? 16 : nw);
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
    if (p.fixed || !base_port || !*base_port) return;
    const uint8_t b = static_cast<uint8_t>(strtoul(base_port, nullptr, 0));   // as device_main1
    for (uint8_t i = 0; i < t.nread; i++) p.rd[i] = static_cast<uint8_t>(b + i);
    for (uint8_t i = 0; i < t.nwrite; i++) p.wr[i] = static_cast<uint8_t>(b + i);
    if (t.base_rule == 1) p.rd[0] = 0xF8;        // RamDisk::applyBasePort
    p.base = b;
    p.moved = true;
}

int dev_ports_collide(const DevPortInfo& ta, const DevPorts& a, const DevPortInfo& tb, const DevPorts& b) {
    for (uint8_t i = 0; i < a.nr; i++)
        for (uint8_t j = 0; j < b.nr; j++) {
            if (a.rd[i] != b.rd[j]) continue;
            // the strobe bits describe the type's own port order: explicit lists keep it
            const bool sa = (ta.rd_side_effect >> i) & 1, sb = (tb.rd_side_effect >> j) & 1;
            if (!(sa && sb)) return a.rd[i];
        }
    for (uint8_t i = 0; i < a.nw; i++)
        for (uint8_t j = 0; j < b.nw; j++)
            if (a.wr[i] == b.wr[j]) return a.wr[i];
    return -1;
}
