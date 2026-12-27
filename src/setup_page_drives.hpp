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
// A change goes into the ini text like any other (the caller's applyConfig)
// and is then made in the running device (applied()): the drive's content,
// its write protection, the folder format. The configuration a Z80 reset
// reverts the drive to follows only when the change is saved: at once
// without a draft (unicard_draft.cpp), else in saved(); discarded() takes
// it back. The page works on the ini text; the running devices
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

// After the plan's write: c.ini is the ini as it is now. Makes the change
// in the running device and puts what happened into p.msg. draft: the change
// is not in the file yet. waits: the ini holds settings that were loaded as a
// whole and wait for the card's restart - only the changed field is the user's,
// the drive's others stay what they are
void applied(const form::Ctx& c, const char* page, form::Plan& p, bool draft, bool waits);
// The draft was saved, `ini` is the file now: what the running drives are
// reverted to by a Z80 reset. restart: settings loaded as a whole wait for the
// card's restart, so only what applied() did counts, as it did it
void saved(const char* ini, bool restart);
// The draft was dropped: the drives applied() changed go back to their
// configuration, the others (an explorer F3 mount) are left alone
void discarded();
// A Z80 reset: the devices revert themselves, there is nothing to take back
void forget();

// What a running drive holds
struct State {
    bool mounted = false;       // something is in the drive
    bool dir = false;           // a folder
    bool read_only = false;     // the image file cannot be written
    uint8_t fs = 0;             // a floppy folder: 1 BASIC, 2 CP/M
    std::string image;          // its path ("" = empty)
    std::string config;         // what a Z80 reset puts into it, ...
    uint8_t config_fs = 0;      // ... and sets: as Want::fs_cfg
    bool config_wp = false;
};

enum What : uint8_t { CH_IMAGE = 1, CH_FS = 2, CH_WP = 4 };

// The drive's configuration as the ini has it now, and which part changed
struct Want {
    const char* image;          // "" = empty
    uint8_t fs_cfg;             // 0 auto, 1 basic, 2 cpm
    bool wp;
    What what;
    bool draft;                 // the change alone: a reset still reverts to the old configuration
};

enum Result : int { R_OK = 0, R_NO_FILE = 1, R_NO_RAM = 2 };

// drive: 0-3 floppy, 0 for a Quick Disk; qd = the section is a [qd]
struct Live {
    bool (*state)(const char* sec, bool qd, unsigned drive, State& st);   // false: the device does not run
    int (*apply)(const char* sec, bool qd, unsigned drive, const Want& w);
    void (*keep)(const char* sec, bool qd, unsigned drive, const Want& w);   // what a reset reverts to; the drive is not touched
    void (*eject)(const char* sec, bool qd, unsigned drive);
    void (*revert)(const char* sec, bool qd, unsigned drive, bool content);  // to that; content: the disk too
};
extern const Live* live;        // nullptr: no running devices to ask

}  // namespace drives
