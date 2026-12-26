#pragma once
// The I/O ports of every device type, without creating a device: what the
// classes declare in getReadPorts/getWritePorts/applyBasePort, as a table.
// One table and one set of rules for everybody who has to know them:
//   - boot (device.cpp parsePortsList -> dev_parse_ports),
//   - the Settings forms (setup_form.cpp: a device's ports, a port change
//     checked against the other devices),
//   - the ini check (ini_check.cpp, INICHECK 0xB3).
// dev_ports_check.cpp static_asserts the bases and counts against the
// device headers. Pure C++: the host tests run it unchanged.
#include <stdint.h>

// The device types, in the table's order (tests/ini_check checks the names)
enum IniDevType : uint8_t {
    INIDEV_SRAMDISK, INIDEV_FDC, INIDEV_QD, INIDEV_RAMDISK, INIDEV_PICO_RD,
    INIDEV_PICO_MGR, INIDEV_PSG, INIDEV_CTC, INIDEV_COUNT
};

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

// A comma-separated port list ("0xD8, 0xD9" or decimal). This IS how boot
// reads read_ports/write_ports (device.cpp parsePortsList calls it):
// entries above 0xFF are dropped, an entry that is no number counts as 0.
// Stores at most max ports, returns how many the list holds (may exceed
// max). *bad: entries that are not wholly a number; *over: entries dropped
// for being above 0xFF.
int dev_parse_ports(const char* s, uint8_t* out, int max, int* bad = nullptr, int* over = nullptr);

// The ports a section listens on, as device_main1 resolves them: explicit
// read_ports/write_ports lists win, then base_port, then the defaults.
struct DevPorts {
    uint8_t nr, nw;
    uint8_t rd[16], wr[16];
    uint8_t base;                  // the first port (the lists' first write or read port)
    bool lists;                    // explicit lists: base_port is not used
    bool fixed;                    // the type has no base port (ctc)
    bool moved;                    // a base_port is in effect
    // What was odd about the ini's values (the ini check reports it; the
    // ports above are what boot uses all the same)
    uint8_t listed_r, listed_w;    // explicit lists: how many ports each names (255 = more)
    uint8_t bad_r, bad_w;          // entries that are not wholly a number (they count as port 00)
    uint8_t over_r, over_w;        // entries above FF (left out)
    uint8_t base_note;             // DEV_BASE_*
    bool halts;                    // explicit lists of the wrong length: setPortsList fails, boot halts
};
enum : uint8_t {
    DEV_BASE_OK = 0,
    DEV_BASE_IGNORED,              // the type has fixed ports
    DEV_BASE_JUNK,                 // not wholly a number
    DEV_BASE_OVER,                 // above FF: the low byte is used
    DEV_BASE_WRAPS,                // the ports pass FF and wrap to 00
};
void dev_resolve_ports(const DevPortInfo& t, const char* read_ports, const char* write_ports,
                       const char* base_port, DevPorts& out);

// The one rule for two devices on a port. Of two listeners the first
// registered answers reads and both get writes, so sharing is a collision
// - except two read listeners that are both strobes (sramdisk and ramdisk
// both listen for the read of 0xF8: neither returns data), the sharing
// that is meant. ia/ib: the port's index in its device's own port order
// (explicit lists keep that order).
bool dev_port_share_ok(const DevPortInfo& ta, uint8_t ia, const DevPortInfo& tb, uint8_t ib, bool write);

// Does a device with ports `a` (type ta) get in the way of an earlier or
// later device with ports `b` (type tb)? Returns -1 or the first port they
// collide on (dev_port_share_ok says no), read ports first.
// DEV_DIR_READ/WRITE: that direction only.
enum : uint8_t { DEV_DIR_READ = 1, DEV_DIR_WRITE = 2, DEV_DIR_BOTH = 3 };
int dev_ports_collide(const DevPortInfo& ta, const DevPorts& a, const DevPortInfo& tb, const DevPorts& b,
                      uint8_t dirs = DEV_DIR_BOTH);
