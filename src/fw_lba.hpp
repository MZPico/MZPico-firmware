#pragma once
// Where a file lies on the SD card, for the firmware update (fw_session.cpp)
#include <stdint.h>
#include "ff.h"

// The largest run of 512-byte blocks, at most max, that is sure to be in one
// piece when it is read from a multiple of it (the cluster, or max)
uint32_t lba_chunk(FIL& f, uint32_t max);
// The SD block number of block `block` of the file, right after an f_read that
// started there and stayed within lba_chunk()
uint32_t lba_of(FIL& f, uint32_t block);
