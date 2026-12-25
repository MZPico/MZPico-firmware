#pragma once
// Moving a key line of the ini without touching anything else (issue #44).
// rewrite_ini (unicard.cpp) can replace, drop or append a key; these two
// keep a line's place:
//
//   SWAP    the lines of keys a and b of [sec] trade places
//   RENAME  the line of key a becomes key b, where it stands
//
// What a "line" is: its text without the line end. A line keeps its own
// indentation, spacing around '=', quoting and trailing comment and travels
// with them; the line ends (CRLF, LF, none on a last line) stay where they
// are. Every other byte of the file is copied as it is: comments, blank
// lines, other keys and sections.
//
// A key written twice in the section is handled as iniparser reads it (the
// LAST definition's value at the FIRST one's place) and as rewrite_ini
// leaves it: the place is the first line, the text is the last line's, the
// other lines go.
//
// RENAME with a value (fileval, already quoted for the file) also replaces
// the value: the line is then "<indent>b<spacing>=<spacing>fileval" and its
// trailing comment goes, as with rewrite_ini. Without one (nullptr or "")
// everything after the key's name stays.
//
// Results: FR_OK; FR_NO_FILE a key is not in the section; FR_EXIST (RENAME)
// b is there already; FR_INVALID_PARAMETER; FR_NOT_ENOUGH_CORE; FR_DENIED a
// file above 16 KB; else the FatFS error. On any error the file is as it
// was.
#include "ff.h"
#include <stddef.h>
#include <stdint.h>

namespace ini_move {

enum Op : uint8_t { NONE = 0, SWAP = 1, RENAME = 2 };

// The text form: in[sz] -> *out[*olen], malloc'd (the caller frees).
FRESULT text(const char* in, size_t sz, const char* sec, Op op, const char* a, const char* b,
             const char* fileval, char** out, size_t* olen);

// The file form, written the way rewrite_ini writes: the whole new text to
// path.tmp, then the old file is removed and the new one renamed. Nothing
// is written when the text would not change. Heap buffers only (the core-1
// stack is ~2 KB); fno is the caller's (~280 bytes with LFN).
FRESULT file(FIL& f, FILINFO& fno, const char* path, const char* sec, Op op, const char* a, const char* b,
             const char* fileval);

}  // namespace ini_move
