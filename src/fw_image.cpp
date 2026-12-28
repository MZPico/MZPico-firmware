// The check of a firmware file: see fw_image.hpp
#include "fw_image.hpp"
#include <stddef.h>
#include <string.h>

namespace fwimg {

const char* text(uint8_t err) {
    switch (err) {
    case NOT_UF2:    return "Not a UF2 file";
    case INCOMPLETE: return "The file is damaged";
    case NOT_PICO:   return "Not for this kind of Pico";
    case TOO_BIG:    return "Too big for this board";
    case NO_MARK:    return "No MZPico firmware (or old)";
    case BOARD:      return "For the other MZPico board";
    case FLASH:      return "For another flash size";
    case WIFI:       return fw_mark.wifi ? "For a Pico without WiFi" : "For a Pico W";
    case LAYOUT:     return "Other flash:/ layout: by USB";
    default:         return "";
    }
}

// "v1.2.3" as one number, *rest = what follows; 0 = not one
static uint32_t number(const char* v, const char** rest) {
    uint32_t n = 0;
    if (*v++ != 'v') return 0;
    for (int part = 0; part < 3; part++) {
        uint32_t k = 0;
        int digits = 0;
        for (; *v >= '0' && *v <= '9' && digits < 3; v++, digits++) k = k * 10 + (uint32_t)(*v - '0');
        if (!digits || (part < 2 && *v++ != '.')) return 0;
        n = n * 1000 + k;
    }
    *rest = v;
    return n + 1;
}

bool newer(const char* v, const char* than) {
    const char *a = "", *b = "";
    const uint32_t x = number(v, &a), y = number(than, &b);
    if (!x || *a) return false;
    return !y || x > y || (x == y && *b);
}

uint32_t crc32(uint32_t crc, const uint8_t* p, uint32_t n) {
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

// The boot ROM's own check of the second stage: CRC-32/MPEG-2 over the first
// 252 bytes. An image that fails it would leave the card in USB mode
static uint32_t boot2_crc(const uint8_t* p) {
    uint32_t c = 0xFFFFFFFFu;
    for (int k = 0; k < 252; k++) {
        c ^= (uint32_t)p[k] << 24;
        for (int i = 0; i < 8; i++) c = (c << 1) ^ (0x04C11DB7u & (0u - (c >> 31)));
    }
    return c;
}

static uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

Err Checker::begin(const FwMark& own, uint32_t size) {
    own_ = &own;
    memset(&mark_, 0, sizeof(mark_));
    i_ = 0; crc_ = 0; marked_ = false;
    mbedtls_sha256_starts(&sha_, 0);
    n_ = size / BLOCK;
    if (!n_) return NOT_UF2;
    return OK;                             // a size that is no whole number of blocks: finish(), after "no UF2 file"
}

Err Checker::block(const uint8_t* b) {
    if (le32(b) != 0x0A324655 || le32(b + 4) != 0x9E5D5157 || le32(b + 508) != 0x0AB16F30) return i_ ? INCOMPLETE : NOT_UF2;
    // the RP2040 family, a flash block (bit 0: "not for the main flash"), one page of payload
    if ((le32(b + 8) & 0x2001) != 0x2000 || le32(b + 28) != 0xE48BFF56 || le32(b + 16) != PAGE) return NOT_PICO;
    if (le32(b + 24) != n_ || le32(b + 20) != i_) return INCOMPLETE;
    if (le32(b + 12) != FLASH_BASE + i_ * PAGE) return i_ ? INCOMPLETE : NOT_PICO;
    if (n_ * PAGE > own_->fs_base) return TOO_BIG;
    const uint8_t* p = b + 32;
    if (i_ == 0 && boot2_crc(p) != le32(p + 252)) return INCOMPLETE;
    if (i_ == 1) {                         // the vector table: a stack in RAM, Thumb code in this image
        const uint32_t sp = le32(p), pc = le32(p + 4);
        if (sp < 0x20000000 || sp > 0x20042000 || pc < FLASH_BASE || pc >= FLASH_BASE + n_ * PAGE || !(pc & 1)) return INCOMPLETE;
    }
    if (!marked_ && !memcmp(p, own_->magic, sizeof(own_->magic))) {
        memcpy(&mark_, p, sizeof(mark_));
        mark_.version[sizeof(mark_.version) - 1] = 0;
        marked_ = true;
        if (mark_.format != 1) return NO_MARK;
        if (mark_.board != own_->board) return BOARD;
        if (mark_.flash_mb != own_->flash_mb) return FLASH;
        if (mark_.wifi != own_->wifi) return WIFI;
        if (mark_.fs_base != own_->fs_base) return LAYOUT;
        // the signature is not part of what is signed: its bytes count as zeros
        static const uint8_t zero[sizeof(mark_.sig)] = {};
        constexpr uint32_t at = offsetof(FwMark, sig), end = at + sizeof(zero);
        mbedtls_sha256_update(&sha_, p, at);
        mbedtls_sha256_update(&sha_, zero, sizeof(zero));
        mbedtls_sha256_update(&sha_, p + end, PAGE - end);
    } else mbedtls_sha256_update(&sha_, p, PAGE);
    crc_ = crc32(crc_, p, PAGE);
    i_++;
    return OK;
}

Err Checker::finish() {
    if (i_ != n_) return INCOMPLETE;
    mbedtls_sha256_finish(&sha_, digest_);
    return marked_ ? OK : NO_MARK;
}

}  // namespace fwimg
