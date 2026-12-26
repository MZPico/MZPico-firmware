#pragma once
// mzpico.ini as text: one key changed, the file read and written. The text
// and the file are separate steps so that Settings can edit a copy in
// memory (the draft, mz_devices/unicard_draft.cpp) with the same rules.
// Heap buffers only (docs/design/core-stacks.md); f and fno are the caller's.
#include "ff.h"
#include <stddef.h>

namespace ini_edit {

constexpr size_t MAX_FILE = 16384;     // a larger ini is refused (FR_DENIED)

// Inside [sec] replace the first "key=..." line (or drop it when val is
// empty), else append "key=val" at the end of the section; a missing
// section is appended. Key "*" with an empty val drops the whole section.
// Everything else is copied verbatim (comments, order, other sections).
// val is written as it is: quoted by the caller where needed. *text is
// malloc'd and NUL-terminated (the caller frees), nullptr on an error.
FRESULT set(const char* in, const char* sec, const char* key, const char* val, char** text, size_t* len);

// The file as malloc'd, NUL-terminated text
FRESULT load(FIL& f, FILINFO& fno, const char* path, char** text, size_t* len);

constexpr size_t PATH_MAX_LEN = 48;    // "flash:/mzpico.ini.tmp" and the like
// "sd:/mzpico.ini" -> "sd:/mzpico.bak"; out holds PATH_MAX_LEN
void bak_path(const char* path, char* out);

// The file replaced by the text. FatFS cannot swap two files in one step:
//   1 write path.tmp    2 delete the old copy    3 path -> old copy
//   4 path.tmp -> path
// A step that fails is undone and the error returned; from step 3 to 4 the
// complete file is the old copy, else it is path. So at any moment - power
// off included - one of the two is whole, and calling again works from there.
// The old copy is mzpico.bak and stays (keep: Setup's Save, "previous
// settings"), or path.old, which goes at the end (a single key written by
// the explorer must not push the previous settings out).
// Room: only path.tmp needs any, a rename none. If it does not fit and
// deleting the old copy makes it fit, that is done first. A full volume is
// FF_FLASH_FULL / FF_SD_FULL (ff_full.hpp).
FRESULT store(FIL& f, FILINFO& fno, const char* path, const char* text, size_t len, bool keep);

// path becomes its .bak (replacing one); no such file is fine. On an error the
// file is still there
FRESULT retire(FILINFO& fno, const char* path);

// load, set, store (the previous settings stay what they are)
FRESULT file(FIL& f, FILINFO& fno, const char* path, const char* sec, const char* key, const char* val);

}  // namespace ini_edit
