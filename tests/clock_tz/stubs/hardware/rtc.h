#pragma once
// The RP2040 RTC as clock.cpp uses it: holds what was set
#include <stdint.h>
typedef struct { int16_t year; int8_t month, day, dotw, hour, min, sec; } datetime_t;
extern datetime_t sim_rtc;
extern bool sim_rtc_on;
static inline void rtc_init(void) { sim_rtc_on = false; }
static inline bool rtc_running(void) { return sim_rtc_on; }
static inline bool rtc_set_datetime(const datetime_t* t) { sim_rtc = *t; sim_rtc_on = true; return true; }
static inline bool rtc_get_datetime(datetime_t* t) { *t = sim_rtc; return sim_rtc_on; }
