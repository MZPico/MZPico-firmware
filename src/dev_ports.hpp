#pragma once
// The I/O ports of every device type, without creating a device: what the
// classes declare in getReadPorts/getWritePorts/applyBasePort, as a table.
// The Settings forms use it to show a device's ports and to check a port
// change against the other devices (setup_form.cpp). dev_ports_check.cpp
// static_asserts the bases and counts against the device headers.
//
// The table has the layout of IniDevPorts in the ini check (issue #32,
// ini_check.hpp): when both are in the tree, one of the two goes.
#include <stdint.h>

struct DevPortInfo {
    const char* name;              // device type (ini section name without digits)
    uint8_t nread, nwrite;
    uint8_t rd[16], wr[16];        // the default ports
    uint8_t base_rule;             // 0 base+i, 1 ramdisk (read 0 stays 0xF8), 2 fixed
    uint8_t deluxe_only;
    uint8_t rd_side_effect;        // bit i: read port i returns no data (a reset strobe)
};

int dev_port_count();
const DevPortInfo& dev_port_info(int i);
const DevPortInfo* dev_port_find(const char* type);   // nullptr: no such device type

// A comma-separated port list ("0xD8, 0xD9" or decimal) exactly as boot
// reads read_ports/write_ports (device.cpp parsePortsList): entries above
// 0xFF are dropped. Stores at most max ports, returns how many it holds.
int dev_parse_ports(const char* s, uint8_t* out, int max);

// The ports a section listens on, as device_main1 resolves them: explicit
// read_ports/write_ports lists win, then base_port, then the defaults.
struct DevPorts {
    uint8_t nr, nw;
    uint8_t rd[16], wr[16];
    uint8_t base;                  // the first port (the lists' first write or read port)
    bool lists;                    // explicit lists: base_port is not used
    bool fixed;                    // the type has no base port (ctc)
    bool moved;                    // a base_port is in effect
};
void dev_resolve_ports(const DevPortInfo& t, const char* read_ports, const char* write_ports,
                       const char* base_port, DevPorts& out);

// Does a device with ports `a` (type ta) get in the way of an earlier or
// later device with ports `b` (type tb) on a port? Two read listeners that
// are both strobes (sramdisk and ramdisk on 0xF8) are the intended
// sharing. Returns -1 or the first port they collide on.
int dev_ports_collide(const DevPortInfo& ta, const DevPorts& a, const DevPortInfo& tb, const DevPorts& b);
