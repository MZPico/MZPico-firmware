#pragma once
// A small POSIX TZ evaluator for the card's clock (clock.cpp): no newlib
// time functions (their setenv/tzset allocate through _malloc_r, outside the
// SDK's malloc lock, and their state is shared by both cores), no
// allocation, plain integer calendar arithmetic - safe on either core and
// host-testable (tests/clock_tz).
//
// Accepted: std offset [dst [offset] [,start[/time],end[/time]]]
//   names: 3+ letters, or <...> (e.g. <+0530>); offsets [+-]h[h][:mm[:ss]]
//   (POSIX sign: west of UTC is positive, so CET-1 is UTC+1); a DST name
//   without an offset is std + 1 h; rules only in the Mm.w.d form (month,
//   week 1-5 with 5 = last, weekday 0 = Sunday), time [+-]h[:mm[:ss]],
//   default 02:00. A DST zone without rules is refused.
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int8_t month, week, wday;   // Mm.w.d
    int32_t time;               // seconds after local midnight (wall time then in force)
} tz_when;

typedef struct {
    int32_t std_off;            // seconds EAST of UTC (CET: +3600)
    int32_t dst_off;
    bool has_dst;
    tz_when start, end;         // DST begins (in std wall time) / ends (in DST wall time)
} tz_rule;

typedef struct {
    int16_t year;               // full year
    int8_t month, day, hour, min, sec;   // 1-12, 1-31, 0-23, 0-59, 0-59
    int8_t wday;                // 0 = Sunday
} tz_tm;

// false: not understood (the rule is then left as UTC)
bool tz_parse(const char* s, tz_rule* r);

// Days since 1970-01-01 for a date (proleptic Gregorian) and back
int32_t tz_days_from_civil(int32_t y, int32_t m, int32_t d);
void tz_civil_from_days(int32_t z, int32_t* y, int32_t* m, int32_t* d);
int8_t tz_days_in_month(int32_t y, int32_t m);

// Seconds since 1970 (UTC) <-> broken-down fields (no zone)
int64_t tz_tm_to_secs(const tz_tm* t);
void tz_secs_to_tm(int64_t s, tz_tm* t);

// A wall time a FAT date can hold: 1980..2107, real days per month, h/m/s
bool tz_valid_local(const tz_tm* t);

// UTC seconds -> local seconds; *dst set when summer time applies
int64_t tz_utc_to_local(const tz_rule* r, int64_t utc, bool* dst);
// Local wall seconds -> UTC. A wall time that occurs twice (the hour the
// clocks go back) is taken as summer time; one skipped (the hour forward)
// as standard time, i.e. it lands an hour later on the dial.
int64_t tz_local_to_utc(const tz_rule* r, int64_t local);

#ifdef __cplusplus
}
#endif
