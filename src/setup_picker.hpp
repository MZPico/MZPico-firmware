#pragma once
// The Settings file picker (unicard FORM op 4, issue #27): one window of a
// directory of sd:/ or flash:/, sorted and filtered here, so the Z80 holds
// 14 entries however big the directory is.
//
// FORM 4 n page section key ""
//   page     the directory, "sd:/", "sd:/games/" (a trailing slash is fine);
//            "" = the list of volumes, plus the row's special values (@menu)
//   section  what the row accepts: one character, '0' + Accept (the FIELD
//            record's aux[0]); empty = any file
//   n        Mode | anchor kind << 4
//   key      the anchor: the name of an entry (M_JUMP: the first letters)
//
// The answer is a stream of REC_SIZE records, one per STSR poll. First the
// header: VERSION@0, flags@1 (H_*), count@2, sel@3 (the entry to put the
// cursor on), hint[29]@4 (what can be picked here), msg[29]@33 (something to
// tell the user, usually empty). Then count entries, sorted: kind@0 (Kind),
// size[6]@1 (as shown, right-aligned), name[60]@7.
//
// Order: "..", directories, files; names without case. A window is found in
// one pass over the directory, so nothing is kept between calls and nothing
// is allocated per entry: the anchor is how the Z80 pages (the entries after
// its last one, before its first one). Entries whose path does not fit an
// ini value (PATH_LEN) are left out and counted in msg.
#include <stdint.h>

namespace pick {

constexpr uint8_t VERSION = 1;
constexpr unsigned REC_SIZE = 67;
constexpr unsigned WIN = 14;           // entries per window: the Z80's list rows
constexpr unsigned NAME_LEN = 59;      // the longest name that can be part of a value
constexpr unsigned PATH_LEN = 63;      // the longest value the form editor holds
constexpr unsigned SCAN_MAX = 4096;    // directory entries read per pass (a looping FAT chain must end)

// What a W_FILE row accepts (FIELD aux[0]). Directories are always listed
// (to walk into); the *_DIR classes can also pick one.
enum Accept : uint8_t {
    A_ANY = 0,          // any file
    A_DSK_DIR = 1,      // a DSK image or a directory (fdc image_diskN)
    A_MZQ_DIR = 2,      // an MZQ image or a directory (qd image)
    A_MZF = 3,          // an MZF/M12 program, @menu, @explorer (sramdisk image)
    A_RUN = 4,          // what the boot menu starts: MZF/M12/DSK/MZQ and the @ programs
    A_UF2 = 5,          // a firmware file (page "Update")
    A_DIR = 6,          // a folder (page "Receive"): each list ends with THIS_DIR
    A_COUNT
};

enum Mode : uint8_t {
    M_FIRST = 0,        // the first window
    M_AFTER = 1,        // the entries after the anchor
    M_BEFORE = 2,       // the entries before it (fewer than a window: the first window)
    M_AT = 3,           // the window that starts at the anchor, or the last window with the
                        // cursor on it (nothing at or after it: the first window)
    M_JUMP = 4,         // the window that starts at the first name beginning with the anchor
                        // text (count 0: there is none)
    M_FIND = 5,         // internal: M_JUMP's first pass
    M_LAST = 6,         // internal: the last window
};

enum Kind : uint8_t { K_UP = 0, K_DIR = 1, K_FILE = 2, K_AUTO = 3 };   // K_AUTO: an anchor the card looks up

enum HFlag : uint8_t {
    H_DIRS = 0x01,      // a directory can be picked
    H_PREV = 0x02,      // entries before the window
    H_NEXT = 0x04,      // entries after it
};

// A_DIR: the entry that stands for the folder shown; it is part of the value
// then ("sd:/games/<this folder>"), and no file name can look like it
extern const char THIS_DIR[];

uint8_t accept_for(const char* type, const char* key);   // the W_FILE row of a catalog key
bool dirs_ok(uint8_t accept);
bool accepts(uint8_t accept, const char* name);          // a file, by its extension
const char* hint(uint8_t accept);
// The special values a class offers besides files ("@menu"...); nullptr ends
const char* special(uint8_t accept, unsigned i);

// One window being collected: offer() every entry of the directory, then
// finish(). buf holds (WIN + 1) * REC_SIZE bytes: the header, then the entries.
struct Window {
    uint8_t* buf;
    uint8_t mode, akind, count, flags;
    uint16_t before, hidden;
    char anchor[NAME_LEN + 1];

    void start(uint8_t* b, uint8_t m, uint8_t kind, const char* name);
    void offer(uint8_t kind, const char* name, uint32_t size);
    void finish(uint8_t accept, uint8_t sel);
    const uint8_t* entry(unsigned i) const { return buf + (i + 1) * REC_SIZE; }
};

}  // namespace pick
