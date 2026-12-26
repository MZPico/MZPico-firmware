// The real src/clock.cpp over a stub RTC: a time zone tried in Settings and
// taken back (clock_try_tz, clock_keep_tz, clock_revert_tz)
#include "clock.hpp"
#include "hardware/rtc.h"
#include <stdio.h>
#include <string.h>

uint64_t sim_us = 0;
datetime_t sim_rtc;
bool sim_rtc_on = false;
static int checks, fails;

static void shows(const char* want, int line) {
    char s[40] = "-";
    tz_tm t;
    if (clock_now_local(&t)) snprintf(s, sizeof(s), "%04d-%02d-%02d %02d:%02d", t.year, t.month, t.day, t.hour, t.min);
    checks++;
    if (strcmp(s, want)) { fails++; printf("FAIL %d: shows %s, expected %s\n", line, s, want); }
}
#define SHOWS(w) shows(w, __LINE__)
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    clock_boot_init("CET-1CEST,M3.5.0,M10.5.0/3", "");
    clock_revert_tz();                                 // nothing tried: nothing happens
    const tz_tm noon = {2026, 12, 27, 12, 0, 0, 0};
    CHECK(clock_set_local(&noon));
    SHOWS("2026-12-27 12:00");
    // tried and taken back: the clock keeps its UTC
    clock_try_tz("JST-9"); SHOWS("2026-12-27 20:00");
    clock_try_tz("UTC0"); SHOWS("2026-12-27 11:00");
    clock_revert_tz(); SHOWS("2026-12-27 12:00");
    clock_revert_tz(); SHOWS("2026-12-27 12:00");
    // the time was kept (set again) in the tried zone: it stays what is shown
    clock_try_tz("JST-9"); CHECK(clock_set_local(&noon)); SHOWS("2026-12-27 12:00");
    clock_revert_tz(); SHOWS("2026-12-27 12:00");
    CHECK(sim_rtc.hour == 11);
    // an NTP answer after that is UTC again
    clock_try_tz("JST-9"); CHECK(clock_set_local(&noon));
    clock_ntp_result(1798369200u, 0);                  // 2026-12-27 11:00 UTC
    SHOWS("2026-12-27 20:00");
    clock_revert_tz(); SHOWS("2026-12-27 12:00");
    // the same with nobody reading the clock in between
    clock_try_tz("JST-9"); CHECK(clock_set_local(&noon));
    clock_ntp_result(1798369200u, 0);
    clock_revert_tz(); SHOWS("2026-12-27 12:00");
    CHECK(sim_rtc.hour == 11 && clock_source() == CLOCK_NTP);
    // kept: the later revert has nothing to take back
    clock_try_tz("JST-9"); clock_keep_tz(); clock_revert_tz(); SHOWS("2026-12-27 20:00");
    // a zone that is not understood, and back to the good one
    clock_try_tz("nonsense"); CHECK(clock_tz_bad()); SHOWS("2026-12-27 12:00");
    clock_revert_tz(); CHECK(!clock_tz_bad()); SHOWS("2026-12-27 20:00");
    printf("clock: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
