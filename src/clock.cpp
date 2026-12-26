#include "clock.hpp"

#include <string.h>
#include <strings.h>
#include "pico/stdlib.h"
#include "hardware/rtc.h"
#include "ff.h"
#include "tz.h"
#ifdef USE_PICO_W
#include "lwip/apps/sntp.h"
#endif

// The RTC holds UTC; every read converts to local wall time with the zone
// rules (tz.c), every set from local wall time converts back. No newlib
// time functions anywhere: their setenv/tzset allocate outside the SDK's
// malloc lock and their state is shared between the cores.

static volatile uint8_t g_source = CLOCK_UNSET;
static bool g_ntp_ever = false;
static uint64_t g_ntp_arrived_us = 0;          // core 1: arrival stamp of the applied result

// core 0 -> core 1 handoff: g_seq odd while core 0 writes
static volatile uint32_t g_seq = 0;
static volatile uint32_t g_ntp_sec = 0, g_ntp_us = 0;
static volatile uint64_t g_ntp_stamp = 0;      // time_us_64 when the answer arrived
static uint32_t g_seq_applied = 0;             // core 1

static bool g_inited = false;                  // core 1: RTC started, zone parsed
static char g_boot_tz[64];                     // [clock] timezone from the boot ini
static tz_rule g_rule;
static bool g_tz_bad = false;                  // the configured zone was not understood
static bool g_tried = false;                   // clock_try_tz: g_old_rule is the zone to go back to
static tz_rule g_old_rule;
static bool g_old_bad = false;
static bool g_set_in_try = false;              // set by hand since the zone was tried
static char g_ntp_server[64];
static bool g_ntp_off = false;

static void parse_zone(const char* tz) {
    g_tz_bad = false;
    if (!tz || !*tz) tz = CLOCK_DEFAULT_TZ;
    if (!tz_parse(tz, &g_rule)) {
        g_tz_bad = true;                           // shown on the Clock page; the default applies
        tz_parse(CLOCK_DEFAULT_TZ, &g_rule);
    }
}

// Boot (core 1, before listen_loop): copies two strings, nothing else -
// the power-up race budget (CLAUDE.md) has no room for more
void clock_boot_init(const char* tz, const char* ntp_server) {
    strncpy(g_boot_tz, tz ? tz : "", sizeof(g_boot_tz) - 1);
    if (!ntp_server || !*ntp_server) ntp_server = "pool.ntp.org";
    g_ntp_off = !strcasecmp(ntp_server, "off");
    strncpy(g_ntp_server, ntp_server, sizeof(g_ntp_server) - 1);
}

// First use (core 1, after serving started): start the RTC, parse the zone
void clock_ensure(void) {
    if (g_inited) return;
    g_inited = true;
    rtc_init();
    parse_zone(g_boot_tz);
}

void clock_set_tz(const char* tz) {
    clock_ensure();
    parse_zone(tz);                                // the RTC keeps UTC: only the display moves
}

void clock_try_tz(const char* tz) {
    clock_ensure();
    if (!g_tried) {
        g_tried = true;
        g_old_rule = g_rule;
        g_old_bad = g_tz_bad;
        g_set_in_try = false;
    }
    parse_zone(tz);
}

void clock_keep_tz(void) { g_tried = false; }

void clock_revert_tz(void) {
    if (!g_tried) return;
    g_tried = false;
    clock_apply_pending();                         // an NTP answer that waits replaces the time set by hand
    tz_tm t;
    const bool shown = g_set_in_try && g_source == CLOCK_MANUAL && clock_now_local(&t);
    g_rule = g_old_rule;
    g_tz_bad = g_old_bad;
    if (shown) clock_set_local(&t);
}

bool clock_tz_bad(void) { return g_tz_bad; }

static void rtc_put_utc(int64_t utc) {
    tz_tm t;
    tz_secs_to_tm(utc, &t);
    datetime_t dt;
    dt.year = t.year; dt.month = t.month; dt.day = t.day;
    dt.dotw = t.wday; dt.hour = t.hour; dt.min = t.min; dt.sec = t.sec;
    rtc_set_datetime(&dt);
}

void clock_apply_pending(void) {
    uint32_t s = g_seq;
    if (s == g_seq_applied || (s & 1)) return;
    __asm volatile("" ::: "memory");
    uint32_t sec = g_ntp_sec, us = g_ntp_us;
    uint64_t stamp = g_ntp_stamp;
    __asm volatile("" ::: "memory");
    if (g_seq != s) return;                    // torn: core 0 wrote meanwhile, next read
    g_seq_applied = s;
    clock_ensure();
    // NOW = the answer + the time since it arrived; the RTC counts whole
    // seconds, so round to the nearest one (within +-0.5 s)
    const uint64_t t_us = (uint64_t)sec * 1000000u + us + (time_us_64() - stamp) + 500000u;
    rtc_put_utc((int64_t)(t_us / 1000000u));
    g_source = CLOCK_NTP;
    g_ntp_arrived_us = stamp;
    g_ntp_ever = true;
}

bool clock_now_local(tz_tm* out) {
    clock_apply_pending();
    if (!g_inited || !rtc_running()) return false;
    datetime_t dt;
    if (!rtc_get_datetime(&dt)) return false;
    tz_tm u = {dt.year, dt.month, dt.day, dt.hour, dt.min, dt.sec, 0};
    tz_secs_to_tm(tz_utc_to_local(&g_rule, tz_tm_to_secs(&u), nullptr), out);
    return true;
}

bool clock_set_local(const tz_tm* t) {
    if (!tz_valid_local(t)) return false;
    clock_ensure();
    rtc_put_utc(tz_local_to_utc(&g_rule, tz_tm_to_secs(t)));
    g_source = CLOCK_MANUAL;
    g_set_in_try = true;
    return true;
}

uint8_t clock_source(void) { return g_source; }

uint32_t clock_ntp_age(void) {
    if (!g_ntp_ever) return 0xFFFFFFFFu;
    return (uint32_t)((time_us_64() - g_ntp_arrived_us) / 1000000u);
}

// FatFS stamps files through get_fattime (linked with --wrap=get_fattime:
// this replaces the fatfs-sdk one, which goes through newlib's mktime /
// localtime_r). Local time; 0 while the clock is not set, as before.
extern "C" DWORD __wrap_get_fattime(void) {
    tz_tm t;
    if (!clock_now_local(&t) || t.year < 1980 || t.year > 2107) return 0;
    return (DWORD)(t.year - 1980) << 25 | (DWORD)t.month << 21 | (DWORD)t.day << 16 |
           (DWORD)t.hour << 11 | (DWORD)t.min << 5 | (DWORD)(t.sec / 2);
}

extern "C" void clock_ntp_result(uint32_t sec, uint32_t us) {
    uint32_t s = g_seq + 1;                    // odd: writing
    g_seq = s;
    __asm volatile("" ::: "memory");
    g_ntp_sec = sec;
    g_ntp_us = us;
    g_ntp_stamp = time_us_64();
    __asm volatile("" ::: "memory");
    g_seq = s + 1;
}

extern "C" void clock_ntp_on_connected(void) {
#ifdef USE_PICO_W
    if (g_ntp_off || !g_ntp_server[0]) return;
    // a new network (or the same one again): ask at once, then every few hours
    if (sntp_enabled()) sntp_stop();
    sntp_setoperatingmode(SNTP_OPMODE_POLL);
    sntp_setservername(0, g_ntp_server);
    sntp_init();
#endif
}
