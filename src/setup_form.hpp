#pragma once
// Settings forms (unicard FORM 0xB2): the setup program's pages as lists of
// rows the firmware composes, so a new page costs flash here and nothing on
// the Z80. The Z80 side is one generic renderer/editor (manager setup.c).
//
// FORM op n page section key value   (2 bytes, 4 strings; unused ones empty)
//
//   op 0 PAGES   the page list of this board, one PAGE_SIZE record per STSR
//                poll: kind@0 (PageKind), label[9]@1. A generic page's label
//                is also its page name for the other ops.
//   op 1 ROWS    the rows of `page`, ROW_SIZE records. The first is the
//                header: VERSION@0, page flags@1 (PF_*), row count@2,
//                pages with unsaved changes@3 (bits 0-7, see below),
//                title[29]@4 (screen row 3; empty = leave the row alone).
//                Then one record per row: widget@0, flags@1 (F_*), y@2
//                (screen row; list pages ignore it), num@3 (W_INFO: the
//                label length, W_SLIDER: the level 0-100, W_TOGGLE: 0/1),
//                text[29]@4 - the row as it is shown, composed here.
//   op 2 FIELD   everything about row n of `page`, FIELD_SIZE bytes of
//                output: widget@0 flags@1 num@2 aux[3]@3 (W_SLIDER: AUDIOSET
//                control, test channel, PSG port; W_FILE: what the picker
//                accepts) section[32]@8 key[32]@40 (the ini key the row
//                edits; a W_LINK row: the page it opens) edit[64]@72 (the
//                text an editor starts with; F_LOCK: why the row cannot be
//                edited) line1[29]@136 line2[29]@165 (the two help lines
//                under a list: the whole value, the description).
//   op 3 SET     changes the row `key` of `section` on `page`; n = Act.
//                RESULT_SIZE bytes of output: code@0 (Res),
//                row@1 (the row to select next, 0xFF none), msg[29]@2 (what
//                to tell the user), name[32]@31 (page "types": the section
//                that was added). A failed write is the usual FatFS error.
//   op 4 DIR     one window of a directory for the file picker of a W_FILE
//                row: setup_picker.hpp.
//   op 5 SAVE    writes the draft (below) to mzpico.ini. A failure is the
//                usual FatFS error and the draft stays.
//   op 6 DISCARD drops the draft and takes back what it changed in the
//                running card. n = 1: Settings is left, the draft is closed.
//
// The draft (mz_devices/unicard_draft.cpp): PAGES opens it. From then on
// every read of the ini and every change - SET, SETCONFIG, WIFISET - works on
// a copy in memory until SAVE; a Z80 reset drops it like DISCARD. Which pages
// hold unsaved changes comes with every answer that can change it, one bit
// per entry of the page list (bit 0 = the first), 0 = nothing is unsaved:
// status bytes 2 (bits 0-7) and 3 (8-15) of SETCONFIG, WIFISET, SAVE and
// DISCARD, and the ROWS header, byte 3 (bits 0-7) and the high half of the
// page flags (8-11).
//
// Pages: "card" (info rows), "sound" (sliders), "ini" (the sections
// of the loaded mzpico.ini: Devices -> "All settings"), "types"
// (section types that can be added), "=<section>" (the keys of a section:
// the catalog's and the file's), "Devices" (a link row per device: name,
// on/off, base port; a link to "ini"), "dev=<section>" (one device: its switch, its port -
// checked against the other devices' ports, src/dev_ports.hpp - and a link
// to "=<section>"), "net" (Pico W: the NET relay keys of [cloud], the WiFi
// page's advanced rows), "RAMdisk" and "rdadv=<section>" (the RAM disks
// page and its cow details: setup_page_ramdisks.hpp), "update" (a firmware
// file: setup_page_update.hpp). Values are read from the loaded ini on
// every call and written through the SETCONFIG path; nothing is cached but
// the unsaved draft.
#include <stdint.h>
#include <string>
#include <vector>

namespace form {

constexpr uint8_t VERSION = 1;
constexpr unsigned PAGE_SIZE = 10;
constexpr unsigned ROW_SIZE = 33;
constexpr unsigned FIELD_SIZE = 194;
constexpr unsigned RESULT_SIZE = 63;
constexpr unsigned MAX_ROWS = 30;      // the Z80's row table

enum Op : uint8_t { OP_PAGES = 0, OP_ROWS = 1, OP_FIELD = 2, OP_SET = 3, OP_DIR = 4, OP_SAVE = 5, OP_DISCARD = 6 };

// OP_SET: what to do with the row
enum Act : uint8_t {
    ACT_SET = 0,        // write `value` (empty: delete the key)
    ACT_NEXT = 1,       // a toggle flips, a choice takes its next value
    ACT_DEFAULT = 2,    // back to the default: the key goes
    ACT_PROBE = 3,      // may a new key `key` be added? (nothing is written)
};

// OP_SET's code
enum Res : uint8_t {
    RES_DONE = 0,
    RES_NO = 1,         // refused, msg says why
    RES_MORE = 2,       // not finished: show msg, then the same SET with the value "+"
};

enum Widget : uint8_t {
    W_INFO = 0,         // text only
    W_TOGGLE = 1,       // CR flips it
    W_CHOICE = 2,       // CR takes the next value
    W_NUMBER = 3,       // typed, range-checked here
    W_PORT = 4,         // typed I/O port
    W_TEXT = 5,         // typed
    W_FILE = 6,         // a path: the file picker's row (typed until it exists)
    W_SLIDER = 7,       // level 0-100 (F_PAN: a left-right slider)
    W_ACTION = 8,       // CR runs it: SET (after the question in edit[], if any), or the Z80 program knows what it is
    W_LINK = 9,         // CR opens the page named by its key
    W_ADD = 10,         // "Add a ..." row of a list
};

enum Flag : uint8_t {
    F_DIM = 0x01,       // shown in the label colour (a default, not in the file)
    F_PAN = 0x02,       // W_SLIDER: pan
    F_EMPTY = 0x02,     // W_FILE: DEL empties it (a drive) - the Z80's footer says "DEL empty", not "DEL default"
    F_SET = 0x04,       // the ini defines the key
    F_LOCK = 0x08,      // not editable: edit[] says why
    F_LIVE = 0x10,      // applies at once (no restart)
    F_ADV = 0x20,       // advanced: a page may hide it
    F_PROT = 0x40,      // the menu needs it: not removable
    F_RAW = 0x80,       // a key the catalog does not know
};

enum PageFlag : uint8_t { PF_LIST = 0x01 };   // a scrolling list (else rows sit at their y); 0xF0: unsaved pages 8-11

// The Z80 program's own pages, and K_FORM: a page it only knows as a form
enum PageKind : uint8_t { K_CARD = 0, K_WIFI = 1, K_SOUND = 2, K_CLOCK = 5, K_FORM = 6, K_EXIT = 7 };

struct Field {
    uint8_t widget, flags, y, num, aux[3];
    char text[29];
    char sec[32];
    char key[32];
    char edit[64];
    char line1[29];
    char line2[29];
};

struct Header { uint8_t flags; char title[29]; };

struct Ctx {
    const char* ini;        // the loaded mzpico.ini, NUL-terminated (pages that need it)
    const uint8_t* card;    // the CARDINFO record (page "card")
    const char* version;    // firmware version text
    const char* update = nullptr;   // how the last firmware update ended (page "card"), "" = none
};

bool needs_ini(const char* page);
bool needs_card(const char* page);

// Calls sink for every row of the page, in order; false = no such page
typedef void (*Sink)(const Field& f, void* user);
bool build(const Ctx& c, const char* page, Header& h, Sink sink, void* user);

// Page list records into out (PAGE_SIZE each); returns the count
unsigned pages(uint8_t* out, unsigned max);
constexpr unsigned MAX_PAGES = 12;     // the Z80's table, and the bits of a ROWS header
// The place of a page in that list, -1: this board does not have it. label
// nullptr: any (a kind other than K_FORM is there once)
int page_index(uint8_t kind, const char* label);

// The pages on which `ini` says something else than `file`, a bit per place in
// the page list (setup_changes.cpp); 0 = nothing to save. file nullptr: it
// cannot be read, so everything counts as unsaved
uint16_t changed_pages(const char* ini, const char* file);

struct Plan {
    uint8_t code = 0, row = 0xFF;
    char msg[29] = {0};
    char name[32] = {0};
    bool write = false;                 // then: section wsec, key wkey = wval
    std::string wsec, wkey, wval;
    struct More { std::string sec, key, val; };
    std::vector<More> more;             // further keys of the same change, written in order after it
    uint8_t move = 0;                   // instead of write - ini_move::Op: 1 the lines of keys wkey and wval of
                                        // wsec trade places, 2 key wkey becomes key wval where it stands
    std::string find_page, find_key;    // after the write: row = this key's row there
    // Back to the empty plan, in place: `p = Plan()` builds a second Plan
    // (~200 bytes) on the caller's stack (4 KB for all of core 1)
    void reset() {
        code = 0; row = 0xFF; msg[0] = 0; name[0] = 0; write = false; move = 0;
        wsec.clear(); wkey.clear(); wval.clear(); more.clear(); find_page.clear(); find_key.clear();
    }
};
// What OP_SET does; false = no such page / act
bool plan(const Ctx& c, const char* page, uint8_t act, const char* sec, const char* key, const char* value, Plan& p);
// The row of `key` on `page`, 0xFF when it has none
uint8_t find_row(const Ctx& c, const char* page, const char* key);

void pack_header(const Header& h, unsigned rows, uint16_t unsaved, uint8_t* out);   // ROW_SIZE
void pack_row(const Field& f, uint8_t* out);                      // ROW_SIZE
void pack_field(const Field& f, uint8_t* out);                    // FIELD_SIZE
void pack_result(const Plan& p, uint8_t* out);                    // RESULT_SIZE

// One ini line the way iniparser reads it (shared with INI 0x9F):
// returns 1 section (a = name), 2 key (a = key, v = value), 0 other
int ini_line(const char* b, const char* e, std::string& a, std::string& v);
std::string lower(std::string v);
// The value iniparser gives for [sec] key (the last definition); false: none
bool ini_value(const char* ini, const char* sec, const char* key, std::string& v);
// The device type of a section: its name without trailing digits, lowercase
std::string section_type(const std::string& name);

}  // namespace form
