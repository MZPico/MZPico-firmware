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

// The whole text to path.tmp, then the old file goes and the new one gets its
// name (FatFS cannot do that in one step). A failed or torn write leaves the
// old file; stopped between the two last steps, only path.tmp is there. A full volume is FF_FLASH_FULL / FF_SD_FULL (ff_full.hpp)
FRESULT store(FIL& f, const char* path, const char* text, size_t len);

// load, set, store
FRESULT file(FIL& f, FILINFO& fno, const char* path, const char* sec, const char* key, const char* val);

}  // namespace ini_edit
