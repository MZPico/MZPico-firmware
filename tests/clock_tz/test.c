// tests/clock_tz: UTC <-> local through src/tz.c, incl. both EU summer-time
// boundaries, a US zone, the repeated and the skipped hour, parsing.
#include <stdio.h>
#include <string.h>
#include "tz.h"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int64_t utc(int y, int mo, int d, int h, int mi, int s) {
    tz_tm t = {(int16_t)y, (int8_t)mo, (int8_t)d, (int8_t)h, (int8_t)mi, (int8_t)s, 0};
    return tz_tm_to_secs(&t);
}

static void local_is(const tz_rule* r, int64_t u, int y, int mo, int d, int h, int mi, int want_dst, const char* what) {
    bool dst;
    tz_tm t;
    tz_secs_to_tm(tz_utc_to_local(r, u, &dst), &t);
    CHECK(t.year == y && t.month == mo && t.day == d && t.hour == h && t.min == mi && (int)dst == want_dst,
          "%s: got %04d-%02d-%02d %02d:%02d dst=%d", what, t.year, t.month, t.day, t.hour, t.min, dst);
}

int main(void) {
    tz_rule cet, us, jst, utc0, ind, bad;
    CHECK(tz_parse("CET-1CEST,M3.5.0,M10.5.0/3", &cet), "parse CET");
    CHECK(tz_parse("EST5EDT,M3.2.0,M11.1.0", &us), "parse EST");
    CHECK(tz_parse("JST-9", &jst) && !jst.has_dst && jst.std_off == 9 * 3600, "parse JST");
    CHECK(tz_parse("UTC0", &utc0) && utc0.std_off == 0, "parse UTC0");
    CHECK(tz_parse("<+0530>-5:30", &ind) && ind.std_off == 5 * 3600 + 1800, "parse <+0530>-5:30");
    CHECK(!tz_parse("CET-1CEST", &bad), "DST without rules refused");
    CHECK(!tz_parse("garbage", &bad) && !tz_parse("", &bad) && !tz_parse("CET-1CEST,M13.5.0,M10.5.0", &bad), "invalid refused");
    CHECK(tz_parse("GMT0BST,M3.5.0/1,M10.5.0", &bad) && bad.dst_off == 3600, "parse UK");

    // EU 2026: summer time from Sun 29 Mar 01:00 UTC, until Sun 25 Oct 01:00 UTC
    local_is(&cet, utc(2026, 3, 29, 0, 59, 59), 2026, 3, 29, 1, 59, 0, "CET just before spring");
    local_is(&cet, utc(2026, 3, 29, 1, 0, 0), 2026, 3, 29, 3, 0, 1, "CEST at spring");
    local_is(&cet, utc(2026, 10, 25, 0, 59, 59), 2026, 10, 25, 2, 59, 1, "CEST just before autumn");
    local_is(&cet, utc(2026, 10, 25, 1, 0, 0), 2026, 10, 25, 2, 0, 0, "CET at autumn");
    local_is(&cet, utc(2026, 12, 20, 21, 41, 0), 2026, 12, 20, 22, 41, 0, "CET winter");
    local_is(&cet, utc(2026, 7, 1, 10, 0, 0), 2026, 7, 1, 12, 0, 1, "CEST summer");
    // US Eastern 2026: EDT from Sun 8 Mar 07:00 UTC until Sun 1 Nov 06:00 UTC
    local_is(&us, utc(2026, 3, 8, 6, 59, 0), 2026, 3, 8, 1, 59, 0, "EST before spring");
    local_is(&us, utc(2026, 3, 8, 7, 0, 0), 2026, 3, 8, 3, 0, 1, "EDT at spring");
    local_is(&us, utc(2026, 11, 1, 5, 59, 0), 2026, 11, 1, 1, 59, 1, "EDT before autumn");
    local_is(&us, utc(2026, 11, 1, 6, 0, 0), 2026, 11, 1, 1, 0, 0, "EST at autumn");
    local_is(&jst, utc(2026, 12, 31, 20, 0, 0), 2027, 1, 1, 5, 0, 0, "JST over the year end");
    local_is(&ind, utc(2026, 1, 1, 0, 0, 0), 2026, 1, 1, 5, 30, 0, "IST half hour");

    // local -> UTC: plain, the repeated hour (taken as summer), the skipped one (lands later)
    CHECK(tz_local_to_utc(&cet, utc(2026, 12, 20, 22, 41, 0)) == utc(2026, 12, 20, 21, 41, 0), "CET local->UTC winter");
    CHECK(tz_local_to_utc(&cet, utc(2026, 7, 1, 12, 0, 0)) == utc(2026, 7, 1, 10, 0, 0), "CEST local->UTC summer");
    CHECK(tz_local_to_utc(&cet, utc(2026, 10, 25, 2, 30, 0)) == utc(2026, 10, 25, 0, 30, 0), "repeated hour = summer");
    CHECK(tz_local_to_utc(&cet, utc(2026, 3, 29, 2, 30, 0)) == utc(2026, 3, 29, 1, 30, 0), "skipped hour lands later");
    CHECK(tz_local_to_utc(&us, utc(2026, 11, 1, 1, 30, 0)) == utc(2026, 11, 1, 5, 30, 0), "US repeated hour = EDT");
    // round trips over a year, every 37 minutes
    { int bad_n = 0; int64_t u;
      for (u = utc(2026, 1, 1, 0, 0, 0); u < utc(2027, 1, 1, 0, 0, 0); u += 37 * 60) {
          int64_t l = tz_utc_to_local(&cet, u, 0);
          if (tz_local_to_utc(&cet, l) != u && !(u >= utc(2026, 10, 25, 1, 0, 0) && u < utc(2026, 10, 25, 2, 0, 0))) bad_n++;
      }
      CHECK(bad_n == 0, "CET round trips (%d bad)", bad_n); }

    // calendar
    CHECK(tz_days_in_month(2024, 2) == 29 && tz_days_in_month(2026, 2) == 28 && tz_days_in_month(2000, 2) == 29 &&
          tz_days_in_month(2100, 2) == 28 && tz_days_in_month(2026, 4) == 30, "days in month");
    { tz_tm t; tz_secs_to_tm(utc(2026, 12, 20, 0, 0, 0), &t); CHECK(t.wday == 0, "2026-12-20 is a Sunday (%d)", t.wday); }
    { tz_tm t; tz_secs_to_tm(utc(1980, 1, 1, 0, 0, 0), &t); CHECK(t.year == 1980 && t.month == 1 && t.day == 1 && t.wday == 2, "1980-01-01 Tuesday"); }
    { tz_tm t; tz_secs_to_tm(utc(2107, 12, 31, 23, 59, 59), &t); CHECK(t.year == 2107 && t.month == 12 && t.day == 31 && t.sec == 59, "2107 end"); }

    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
