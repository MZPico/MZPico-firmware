// See piece_file.hpp
#include "piece_file.hpp"
#include <stdlib.h>

constexpr uint32_t RESERVE = 4 * 1024;          // as unicard's CLOUD_HEAP_RESERVE

uint8_t* piece_buffer(uint32_t max, uint32_t min, uint32_t* got) {
    for (uint32_t n = max; n >= min; n /= 2) {
        uint8_t* b = static_cast<uint8_t*>(malloc(n));
        void* reserve = malloc(RESERVE);
        free(reserve);
        if (b && reserve) { *got = n; return b; }
        free(b);
    }
    return nullptr;
}

FRESULT file_room(FIL* f, uint32_t size) {
    if (!size || f_expand(f, size, 1) == FR_OK) return FR_OK;
    FRESULT r = f_lseek(f, size);
    if (r != FR_OK) return r;
    if (f_tell(f) != size) return FR_DENIED;
    return f_lseek(f, 0);
}

FRESULT file_close(FIL* f) {
    const FRESULT r = f_close(f);
    if (r != FR_OK) { f->flag = 0; f_close(f); }        // nothing left to write
    return r;
}
