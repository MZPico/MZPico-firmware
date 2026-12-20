#pragma once
#include <cstdint>
#include <cstring>
constexpr unsigned CARD_INFO_SIZE = 64;
inline void card_info(uint8_t out[CARD_INFO_SIZE]) { memset(out, 0, CARD_INFO_SIZE); out[0] = 2; out[3] = 1; }
inline int g_restarts = 0;
inline void card_restart(void) { g_restarts++; }
#include "ff.h"
inline int card_write_default_ini(const char* vol, FIL&) { return (!strcmp(vol, "sd:") || !strcmp(vol, "flash:")) ? 0 : 6; }
