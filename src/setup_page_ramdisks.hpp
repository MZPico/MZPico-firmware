#pragma once
// Settings: the RAM disks page (issue #30), a form of the card
// (setup_form.hpp). The page "RAMdisks" shows [pico_rd] and [ramdisk] in
// plain words - on/off, size, where the content is kept, the image, write
// protect - and says whether the choice fits: in the RAM the card has for
// them at the next boot, and on the volume that holds the image.
// "rdadv=<section>" holds the details of mode=cow.
//
// Like setup_form.cpp this works on the ini text the caller read; what it
// needs from the card comes through the three rd_* functions below
// (setup_page_ramdisks_env.cpp in the firmware, the tests bring their own).
#include "setup_form.hpp"

struct IniDiskRam;                     // ini_check.hpp

namespace rdpage {

extern const char PAGE[];              // "RAMdisks": the label in the page list is the page's name
bool is_page(const char* page);        // PAGE or "rdadv=<section>"
bool build(const form::Ctx& c, const char* page, form::Header& h, form::Sink sink, void* user);
bool plan(const form::Ctx& c, const char* page, uint8_t act, const char* sec, const char* key, const char* value, form::Plan& p);
// The Devices page's "Switched on" for a RAM disk the ini does not have:
// the change this page's switch makes (the PicoRD as a file on flash:/,
// the fit check, the port check). false: `sec` is not such a disk - the
// Devices page does it its own way. p.row is this page's: the caller sets
// find_page/find_key for its own
bool plan_new(const form::Ctx& c, uint8_t act, const char* sec, form::Plan& p);

// What the pages say about RAM - "Fits?" of the disks that are switched on,
// "Copy into RAM" of the SRAM card - for the ini check (INICHECK,
// ini_check_run.cpp): one heap figure, one verdict, one source. Each is
// judged beside all the others. held: heap the caller took that the pages
// would not see taken. out has INI_RAM_JUDGED records (ini_check.hpp);
// returns how many (0-3; 0 too when the free heap is not known).
int ram_verdicts(const char* ini, uint32_t held, IniDiskRam* out);

// ---- what the page asks the card ----

// Bytes of heap the RAM disks can have at the next boot: what is free now
// plus what the running RAM disks hold (sec_a, sec_b: their sections; the
// heap everything else took at this boot is taken again). ini: the text the
// caller holds on the heap meanwhile. 0 = not known.
uint32_t rd_ram_free(const char* ini, const char* sec_a, const char* sec_b);
enum { ST_NO_VOLUME = -2, ST_NO_DIR = -1, ST_MISSING = 0, ST_FILE = 1, ST_DIR = 2 };
// A path on sd:/ or flash:/: ST_*; *size = a file's length
int rd_stat(const char* path, uint32_t* size);
// Free space of the path's volume in KB; false = no such volume
bool rd_vol_free_kb(const char* path, uint32_t* kb);

// ---- the fit estimate (the tests check it directly) ----

enum Fit : uint8_t { FIT_YES = 0, FIT_MAYBE = 1, FIT_NO = 2, FIT_UNKNOWN = 3 };
// Closer than this to the limit, either way, the answer is "maybe"
constexpr uint32_t RAM_MARGIN = 8 * 1024;
// need: the disk's buffers; has: what is left for it. Small needs (a file
// source) are below what the estimate can tell: they fit.
Fit ram_fit(uint32_t need, uint32_t has);
// The heap a RAM disk takes at boot. backing: 0 RAM, 1 file, 2 cow
uint32_t ram_need(uint8_t backing, uint32_t size, uint32_t pool_kb);

// ---- for the pages of other devices that take RAM (setup_page_sram.cpp) ----

// The heap the next boot has for the SRAM card's copy beside the RAM disks
// that are on: rd_ram_free(), plus the copy the card holds now, minus what
// they take. false = not known.
bool ram_beside_disks(const char* ini, uint32_t& has);
// The page's sentences about RAM, o[29]: "RAM: needs 8K, has 143K" (known:
// has is) and the refusal "Needs 8K of RAM, has 2K"
void ram_text(uint32_t need, uint32_t has, bool known, char* o);
void ram_refusal(uint32_t need, uint32_t has, char* o);

}  // namespace rdpage

namespace form {
// setup_form.cpp, the Devices page's rule for the pages in files of their
// own: would the device `sec`, switched on, get a port of another running
// device? Then msg[29] names it.
bool dev_on_clash(const char* ini, const char* sec, char* msg);
}
