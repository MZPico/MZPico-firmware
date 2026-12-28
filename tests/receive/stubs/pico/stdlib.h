#pragma once
#include <stdint.h>
typedef uint64_t absolute_time_t;
extern "C++" uint32_t rx_ms(void);
inline absolute_time_t get_absolute_time(void) { return rx_ms(); }
inline uint32_t to_ms_since_boot(absolute_time_t t) { return (uint32_t)t; }
