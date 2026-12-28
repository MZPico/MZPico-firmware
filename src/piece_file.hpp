#pragma once
// For files that arrive piece by piece (fw_fetch.cpp, receive.cpp): the buffer
// between the network and the storage, and room for the whole file in advance.
#include <stdint.h>
#include "ff.h"

// The largest of max, max/2, ... min bytes that leaves the heap a reserve for
// lwIP; *got = its size. nullptr: not enough memory
uint8_t* piece_buffer(uint32_t max, uint32_t min, uint32_t* got);
// A file just created gets room for `size` bytes, in one piece if there is
// one, and stands at its start again. FR_DENIED: the volume is full. What the
// room holds is undefined until it is written
FRESULT file_room(FIL* f, uint32_t size);
// f_close, but closed in any case: FatFS keeps a file open (and so locked,
// until the card restarts) when its last write fails
FRESULT file_close(FIL* f);
