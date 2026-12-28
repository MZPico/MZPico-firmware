// See fw_lba.hpp. FatFS keeps the cluster of the last access in FIL::clust;
// `database` is the volume's first data block, counted from the start of the
// card (not of the partition).
#include "fw_lba.hpp"

uint32_t lba_chunk(FIL& f, uint32_t max) {
    const uint32_t c = f.obj.fs->csize;         // a power of two, as max is
    return c < max ? c : max;
}

uint32_t lba_of(FIL& f, uint32_t block) {
    const FATFS* fs = f.obj.fs;
    return (uint32_t)(fs->database + (LBA_t)fs->csize * (f.clust - 2) + (block & (fs->csize - 1u)));
}
