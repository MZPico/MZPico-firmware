#pragma once
// Settings: the SRAM card's own rows (issue #43) on its Devices sub-page,
// "dev=<the sramdisk section>": between the page's "Base port" and "All its
// settings..." rows come
//
//   Boots at start   allow_boot  off: the ROM does not see the card at all;
//                                refused for @menu / @explorer (no way back)
//   Read only        read_only   counts only for a RAM copy
//   Copy into RAM    in_ram      @menu / @explorer only; costs the image's
//                                length in RAM: the RAM disks page's fit check
//   Size             size        sramdisk.cpp does not use it while the card
//                                has an image: shown, not set
//
// The rows say what sramdisk.cpp does with the keys, not what the catalog
// lets one write: a key that has no effect in the configuration is locked
// with the reason (and can only be taken out, with DEL, if the file has it).
//
// Like setup_form.cpp this works on the ini text the caller read; the card
// is asked through the two sr_* functions (setup_page_sram_env.cpp; the
// tests bring their own) and the RAM disks page's rd_* ones.
#include "setup_form.hpp"

namespace srpage {

// "dev=<section>" of an sramdisk section
bool is_page(const char* page);
// One of the four keys above (the page's other rows stay setup_form.cpp's)
bool is_key(const char* key);

// The sub-page: `base` (setup_form.cpp's builder) makes the device's rows,
// these are put before its last one. Called from form::build(), not from
// under the base builder's frame.
typedef bool (*Builder)(const form::Ctx& c, const char* page, form::Header& h, form::Sink sink, void* user);
bool build(const form::Ctx& c, const char* page, form::Header& h, form::Sink sink, void* user, Builder base);
bool plan(const form::Ctx& c, const char* page, uint8_t act, const char* key, const char* value, form::Plan& p);

// The Menu page's "At power-on" is about to write p: this card's image. With
// @menu / @explorer the card must be seen by the ROM and its RAM copy, when
// the ini asks for one, must fit - else nothing starts the menu and nothing
// leads back to Settings. allow_boot=false goes with the same change; a copy
// that surely does not fit is refused.
void guard_image(const form::Ctx& c, form::Plan& p);

// ---- for the RAM disks page and the ini check: one heap, one account ----

// The RAM copy of the card: what the running card holds (free again at the
// next boot) and what the ini asks for (0: none). sec: the section, the
// first sramdisk of the file. false: no memory to look
struct RamCopy { char sec[32] = {0}; uint32_t held = 0, need = 0; };
bool ram_copy(const char* ini, RamCopy& out);

// ---- what the page asks the card ----

// The length of an image built into the firmware ("@menu", "@explorer":
// the MZF with its 128-byte header - what a RAM copy takes); 0 = not one
uint32_t sr_image_bytes(const char* image);
// Heap the running SRAM card `sec` holds for its RAM copy (0: none, not running)
uint32_t sr_ram_held(const char* sec);

}  // namespace srpage
