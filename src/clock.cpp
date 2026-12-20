#include "clock.hpp"

#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "pico/stdlib.h"
#include "pico/aon_timer.h"
#include "hardware/rtc.h"
#include "ff.h"
#ifdef USE_PICO_W
#include "lwip/apps/sntp.h"
#endif

static volatile uint8_t g_source = CLOCK_UNSET;
static uint64_t g_ntp_applied_us = 0;          // core 1: time_us_64 of the last applied sync
static bool g_ntp_ever = false;

// core 0 -> core 1 handoff: g_seq odd while core 0 writes
static volatile uint32_t g_seq = 0;
static volatile uint32_t g_ntp_sec = 0, g_ntp_us = 0;
static volatile uint64_t g_ntp_stamp = 0;      // time_us_64 when the answer arrived
static uint32_t g_seq_applied = 0;             // core 1

static bool g_rtc_up = false;                  // core 1: rtc_init done (never read a block in reset)
static char g_tz[64];
static char g_ntp_server[64];
static bool g_ntp_off = false;

static bool g_inited = false;                   // core 1: RTC started, TZ applied
static char g_boot_tz[64];                     // [clock] timezone from the boot ini

static void apply_tz(const char* tz) {
    if (!tz || !*tz) tz = CLOCK_DEFAULT_TZ;
    strncpy(g_tz, tz, sizeof(g_tz) - 1);
    g_tz[sizeof(g_tz) - 1] = 0;
    setenv("TZ", g_tz, 1);
    tzset();
}

// First use (core 1, never before listen_loop on the boot path unless a
// device writes a file there): start the RTC, apply the boot zone
void clock_ensure(void) {
    if (g_inited) return;
    g_inited = true;
    if (!g_rtc_up) { rtc_init(); g_rtc_up = true; }   // once: a second rtc_init would stop it
    apply_tz(g_boot_tz);
}

void clock_set_tz(const char* tz) {
    clock_ensure();
    // the RTC holds wall time: the same moment, re-expressed in the new zone
    struct timespec ts;
    const bool have = aon_timer_is_running() && aon_timer_get_time(&ts);
    apply_tz(tz);
    if (have) aon_timer_set_time(&ts);
}

// Boot (core 1, before listen_loop): copies two strings, nothing else -
// the power-up race budget (CLAUDE.md) has no room for rtc_init/tzset
void clock_boot_init(const char* tz, const char* ntp_server) {
    strncpy(g_boot_tz, tz ? tz : "", sizeof(g_boot_tz) - 1);
    if (!ntp_server || !*ntp_server) ntp_server = "pool.ntp.org";
    g_ntp_off = !strcasecmp(ntp_server, "off");
    strncpy(g_ntp_server, ntp_server, sizeof(g_ntp_server) - 1);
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
    // the time since the answer arrived, so the RTC is set to NOW
    uint64_t now = time_us_64();
    uint64_t t_us = (uint64_t)sec * 1000000u + us + (now - stamp);
    struct timespec ts;
    ts.tv_sec = (time_t)(t_us / 1000000u);
    ts.tv_nsec = (long)(t_us % 1000000u) * 1000;
    clock_ensure();
    aon_timer_set_time(&ts);                   // UTC -> local fields via the TZ rules
    g_source = CLOCK_NTP;
    g_ntp_applied_us = now;
    g_ntp_ever = true;
}

void clock_mark_manual(void) { g_source = CLOCK_MANUAL; }
uint8_t clock_source(void) { return g_source; }

uint32_t clock_ntp_age(void) {
    if (!g_ntp_ever) return 0xFFFFFFFFu;
    return (uint32_t)((time_us_64() - g_ntp_applied_us) / 1000000u);
}

// FatFS stamps files through get_fattime (fatfs-sdk my_rtc.c, linked with
// --wrap=get_fattime): bring in a pending NTP result first. Without a set
// clock FatFS gets 0, as before.
extern "C" DWORD __real_get_fattime(void);
extern "C" DWORD __wrap_get_fattime(void) {
    clock_apply_pending();
    return __real_get_fattime();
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
