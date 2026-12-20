#pragma once
#include <cstdint>
#include <cstring>
constexpr unsigned CARD_INFO_SIZE = 64;
inline void card_info(uint8_t out[CARD_INFO_SIZE]) { memset(out, 0, CARD_INFO_SIZE); out[0] = 1; out[3] = 1; }
