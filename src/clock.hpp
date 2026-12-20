#pragma once
#include <stdint.h>

// The card's calendar clock: the RP2040 RTC, holding LOCAL wall time - what
// the Unicard RTC commands (RTCGETD/T, RTCSETD/T, unicard.cpp) read and write,
// and what FatFS stamps files with (get_fattime: the SDK's aon timer maps the
// RTC fields through mktime/localtime_r, i.e. through the TZ rules).
//
// Core split (the SDK has no newlib locks, so TZ state must stay on ONE core):
// - core 1 owns everything calendar: TZ (setenv/tzset), the RTC fields, and
//   applying an NTP result (clock_apply_pending, run lazily before every
//   read: RTCGET, CARDINFO, get_fattime via --wrap);
// - core 0 (Pico W) runs lwIP SNTP and only hands over UTC seconds plus the
//   moment they arrived (a sequence-locked pair, clock_ntp_result).
// NTP starts as soon as WiFi reaches CONNECTED (first connect, reconnects,
// a WIFISET network change) and re-syncs every few hours.

enum ClockSource : uint8_t { CLOCK_UNSET = 0, CLOCK_MANUAL = 1, CLOCK_NTP = 2 };

// The default zone when [cloud] timezone is absent or empty: Central Europe
#define CLOCK_DEFAULT_TZ "CET-1CEST,M3.5.0,M10.5.0/3"

// Core 1, at boot (after the ini is loaded): only remembers the [clock]
// timezone and ntp_server ("off" = no sync; empty = pool.ntp.org). The RTC
// start and tzset happen at the first use (clock_ensure), after serving began.
void clock_boot_init(const char* tz, const char* ntp_server);
// Core 1: start the RTC and apply the zone if not done yet
void clock_ensure(void);
// Core 1: a new zone (POSIX TZ string; empty = the default). The RTC keeps
// its wall time; NTP results from now on land in the new zone.
void clock_set_tz(const char* tz);
// Core 1: apply a pending NTP result (cheap when there is none)
void clock_apply_pending(void);
// Core 1: the Z80 set the time (Unicard RTCSET)
void clock_mark_manual(void);
uint8_t clock_source(void);
// Seconds since the last NTP sync; 0xFFFFFFFF = never
uint32_t clock_ntp_age(void);

// Core 0 (Pico W): lwIP SNTP results (SNTP_SET_SYSTEM_TIME_US in lwipopts.h)
// and the WiFi state machine's CONNECTED edge
#ifdef __cplusplus
extern "C" {
#endif
void clock_ntp_result(uint32_t sec, uint32_t us);
void clock_ntp_on_connected(void);
#ifdef __cplusplus
}
#endif
