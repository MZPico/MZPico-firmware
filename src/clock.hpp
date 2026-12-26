#pragma once
#include <stdint.h>
#include "tz.h"

// The card's calendar clock: the RP2040 RTC, holding UTC. Every read gives
// LOCAL wall time through the [clock] timezone rules (tz.c: summer time
// switches by itself), every set from local wall time converts back - for
// the Unicard RTC commands (RTCGETD/T, RTCSETD/T, unicard.cpp), FatFS file
// dates (get_fattime) and the Settings Clock page.
//
// Core split: core 1 owns the RTC and the zone; core 0 (Pico W) runs lwIP
// SNTP and only hands over UTC seconds plus their arrival time (a
// sequence-locked pair, clock_ntp_result), which core 1 applies before its
// next read. NTP starts as soon as WiFi reaches CONNECTED (first connect,
// reconnects, a WIFISET network change) and re-syncs every 6 hours.
//
// The RTC has no battery and rtc_init clears it: the time is lost when the
// card restarts (power-off, Settings "Restart the card", any Pico reboot);
// a Z80 reset keeps it.

enum ClockSource : uint8_t { CLOCK_UNSET = 0, CLOCK_MANUAL = 1, CLOCK_NTP = 2 };

// The default zone when [clock] timezone is absent or empty: Central Europe
#define CLOCK_DEFAULT_TZ "CET-1CEST,M3.5.0,M10.5.0/3"

// Core 1, at boot (after the ini is loaded): only remembers the [clock]
// timezone and ntp_server ("off" = no sync; empty = pool.ntp.org). The RTC
// start and the zone parse happen at the first use (clock_ensure).
void clock_boot_init(const char* tz, const char* ntp_server);
// Core 1: start the RTC and parse the zone if not done yet
void clock_ensure(void);
// Core 1: a new zone (POSIX TZ; empty = the default). The RTC keeps UTC,
// so the shown time moves to the new zone at once.
void clock_set_tz(const char* tz);
// Core 1: a zone that may be taken back - an unsaved change of Settings.
// The first try remembers the zone before it; keep() makes the current one
// final, revert() returns to the remembered one (nothing to do without a
// try; no allocation, no storage: a Z80 reset calls it). A date or time set
// by hand meanwhile was given in the tried zone: revert() keeps what the
// clock shows, else its UTC
void clock_try_tz(const char* tz);
void clock_keep_tz(void);
void clock_revert_tz(void);
// The configured zone was not understood (the default applies)
bool clock_tz_bad(void);
// Core 1: apply a pending NTP result (cheap when there is none)
void clock_apply_pending(void);
// Core 1: local wall time now; false while the clock is not set
bool clock_now_local(tz_tm* out);
// Core 1: set from local wall time (the Z80, Unicard RTCSET); false = refused
bool clock_set_local(const tz_tm* t);
uint8_t clock_source(void);
// Seconds since the last NTP answer arrived; 0xFFFFFFFF = never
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
