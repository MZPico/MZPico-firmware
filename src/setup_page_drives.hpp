#pragma once
// The Settings "Drives" page (issue #28): floppy drives 1-4 of every [fdc]
// section and the Quick Disk of every [qd] section, as forms (setup_form.hpp).
//
//   "Drives"            one link row per drive: what is in it. A controller
//                       that is switched off or not in the ini is one link
//                       row to its Devices page ("dev=<section>").
//   "drv=<n><section>"  one drive, n = 1-4 (a floppy drive) or 0 (the Quick
//                       Disk): "drv=1fdc", "drv=0qd". Rows: the disk (W_FILE:
//                       an image or a folder, DEL = empty), for a floppy the
//                       folder format (fs_disk<n>: auto / BASIC / CP/M), the
//                       write protection (write_protected<n>, [qd]
//                       write_protected).
//
// A change is written to the ini like any other (the caller's applyConfig)
// and then made in the running device (applied()): the drive's content, its
// write protection, the folder format - and the configuration a Z80 reset
// reverts the drive to. The page works on the ini text; the running devices
// are reached through `live`, which mz_devices/setup_drives_live.cpp installs (host
// tests of the forms alone run without it: every change is then "after a
// restart", as for a device that is not running).
#include "setup_form.hpp"
#include <string>

namespace drives {

bool is_page(const char* page);

// As form::build / form::plan, for the pages above
bool build(const form::Ctx& c, const char* page, form::Header& h, form::Sink sink, void* user);
bool plan(const form::Ctx& c, const char* page, uint8_t act, const char* key, const char* value, form::Plan& p);

// After the plan's write: c.ini is the file as it is now. Makes the change
// in the running device and puts what happened into p.msg
void applied(const form::Ctx& c, const char* page, form::Plan& p);

// What a running drive holds
struct State {
    bool mounted = false;       // something is in the drive
    bool dir = false;           // a folder
    bool read_only = false;     // the image file cannot be written
    uint8_t fs = 0;             // a floppy folder: 1 BASIC, 2 CP/M
    std::string image;          // its path ("" = empty)
};

enum What : uint8_t { CH_IMAGE = 0, CH_FS = 1, CH_WP = 2 };

// The drive's configuration as the ini has it now, and which part changed
struct Want {
    const char* image;          // "" = empty
    uint8_t fs_cfg;             // 0 auto, 1 basic, 2 cpm
    bool wp;
    What what;
};

enum Result : int { R_OK = 0, R_NO_FILE = 1, R_NO_RAM = 2 };

// drive: 0-3 floppy, 0 for a Quick Disk; qd = the section is a [qd]
struct Live {
    bool (*state)(const char* sec, bool qd, unsigned drive, State& st);   // false: the device does not run
    int (*apply)(const char* sec, bool qd, unsigned drive, const Want& w);
};
extern const Live* live;        // nullptr: no running devices to ask

}  // namespace drives
