#pragma once
// Is a .uf2 file a complete MZPico firmware for this very board? Fed block by
// block (512 bytes each); no file or flash access here, so the host tests run
// it unchanged (tests/fw_update).
#include <stdint.h>
#include "fw_mark.hpp"

namespace fwimg {

constexpr uint32_t BLOCK = 512;            // a UF2 block, and an SD card block
constexpr uint32_t PAGE = 256;             // its payload: one flash page
constexpr uint32_t FLASH_BASE = 0x10000000;

enum Err : uint8_t {
    OK = 0,
    NOT_UF2,        // no UF2 file
    INCOMPLETE,     // blocks missing, repeated or out of order, or a cut file
    NOT_PICO,       // for another chip, or not a flash image from its start
    TOO_BIG,        // would run into flash:/
    NO_MARK,        // no MZPico firmware (the formatter, another program), or one from before this feature
    BOARD,          // Frugal/Deluxe
    FLASH,          // 2M/16M
    WIFI,           // Pico/Pico W
    LAYOUT,         // flash:/ starts elsewhere
    ERR_COUNT
};
const char* text(uint8_t err);             // at most 28 characters

uint32_t crc32(uint32_t crc, const uint8_t* p, uint32_t n);   // zlib's; start with 0

class Checker {
public:
    // own: the running card's record; size: of the file
    Err begin(const FwMark& own, uint32_t size);
    Err block(const uint8_t* b);           // the next one; not OK: stop
    Err finish();                          // after the last one
    uint32_t blocks() const { return n_; }
    uint32_t done() const { return i_; }
    uint32_t crc() const { return crc_; }  // of the payloads, in order
    const char* version() const { return mark_.version; }
private:
    const FwMark* own_ = nullptr;
    FwMark mark_{};
    uint32_t n_ = 0, i_ = 0, crc_ = 0;
    bool marked_ = false;
};

}  // namespace fwimg
