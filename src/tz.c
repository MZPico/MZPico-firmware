#include "tz.h"

// ---- calendar (H. Hinnant's days_from_civil / civil_from_days) ----

int32_t tz_days_from_civil(int32_t y, int32_t m, int32_t d) {
    y -= m <= 2;
    const int32_t era = (y >= 0 ? y : y - 399) / 400;
    const int32_t yoe = y - era * 400;
    const int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void tz_civil_from_days(int32_t z, int32_t* y, int32_t* m, int32_t* d) {
    z += 719468;
    const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int32_t doe = z - era * 146097;
    const int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int32_t mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp + (mp < 10 ? 3 : -9);
    *y = yoe + era * 400 + (*m <= 2);
}

int8_t tz_days_in_month(int32_t y, int32_t m) {
    static const int8_t dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) return 0;
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return dim[m - 1];
}

bool tz_valid_local(const tz_tm* t) {
    return t->year >= 1980 && t->year <= 2107 && t->month >= 1 && t->month <= 12 &&
           t->day >= 1 && t->day <= tz_days_in_month(t->year, t->month) &&
           t->hour >= 0 && t->hour < 24 && t->min >= 0 && t->min < 60 && t->sec >= 0 && t->sec < 60;
}

static int32_t floor_div(int64_t a, int32_t b, int64_t* rem) {
    int64_t q = a / b, r = a % b;
    if (r < 0) { r += b; q--; }
    *rem = r;
    return (int32_t)q;
}

int64_t tz_tm_to_secs(const tz_tm* t) {
    return (int64_t)tz_days_from_civil(t->year, t->month, t->day) * 86400 +
           t->hour * 3600 + t->min * 60 + t->sec;
}

void tz_secs_to_tm(int64_t s, tz_tm* t) {
    int64_t rem;
    const int32_t days = floor_div(s, 86400, &rem);
    int32_t y, m, d;
    tz_civil_from_days(days, &y, &m, &d);
    t->year = (int16_t)y; t->month = (int8_t)m; t->day = (int8_t)d;
    t->hour = (int8_t)(rem / 3600); t->min = (int8_t)(rem / 60 % 60); t->sec = (int8_t)(rem % 60);
    t->wday = (int8_t)(((days % 7) + 7 + 4) % 7);   // 1970-01-01 was a Thursday
}

// ---- parsing ----

static bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }

static const char* parse_name(const char* p) {
    if (*p == '<') {
        const char* q = p + 1;
        while (*q && *q != '>') q++;
        if (*q != '>' || q - p < 4) return 0;        // <..> with at least 3 characters
        return q + 1;
    }
    const char* q = p;
    while (is_alpha(*q)) q++;
    return q - p >= 3 ? q : 0;
}

static const char* parse_num(const char* p, int32_t* v, int32_t max) {
    if (!is_digit(*p)) return 0;
    int32_t n = 0;
    int k = 0;
    while (is_digit(*p) && k < 3) { n = n * 10 + (*p - '0'); p++; k++; }
    if (is_digit(*p) || n > max) return 0;
    *v = n;
    return p;
}

// [+-]hh[:mm[:ss]] in seconds (sign kept as written)
static const char* parse_time(const char* p, int32_t* secs, int32_t max_h) {
    int32_t sign = 1, h = 0, m = 0, s = 0;
    if (*p == '+') p++;
    else if (*p == '-') { sign = -1; p++; }
    if (!(p = parse_num(p, &h, max_h))) return 0;
    if (*p == ':') { if (!(p = parse_num(p + 1, &m, 59))) return 0;
        if (*p == ':') { if (!(p = parse_num(p + 1, &s, 59))) return 0; } }
    *secs = sign * (h * 3600 + m * 60 + s);
    return p;
}

static const char* parse_when(const char* p, tz_when* w) {
    int32_t m, n, d;
    if (*p != 'M') return 0;                         // only the Mm.w.d form
    if (!(p = parse_num(p + 1, &m, 12)) || m < 1 || *p != '.') return 0;
    if (!(p = parse_num(p + 1, &n, 5)) || n < 1 || *p != '.') return 0;
    if (!(p = parse_num(p + 1, &d, 6))) return 0;
    w->month = (int8_t)m; w->week = (int8_t)n; w->wday = (int8_t)d;
    w->time = 2 * 3600;
    if (*p == '/') { if (!(p = parse_time(p + 1, &w->time, 167))) return 0; }
    return p;
}

bool tz_parse(const char* s, tz_rule* r) {
    tz_rule t = {0, 0, false, {0, 0, 0, 0}, {0, 0, 0, 0}};
    const char* p = s;
    int32_t off;
    bool ok = false;
    do {
        if (!p || !(p = parse_name(p))) break;
        if (!(p = parse_time(p, &off, 24))) break;
        t.std_off = -off;                            // POSIX: west is positive
        t.dst_off = t.std_off;
        if (*p) {
            if (!(p = parse_name(p))) break;
            t.has_dst = true;
            t.dst_off = t.std_off + 3600;
            if (*p && *p != ',') { if (!(p = parse_time(p, &off, 24))) break; t.dst_off = -off; }
            if (*p != ',') break;                    // DST needs its rules
            if (!(p = parse_when(p + 1, &t.start)) || *p != ',') break;
            if (!(p = parse_when(p + 1, &t.end))) break;
        }
        ok = *p == 0;
    } while (0);
    if (ok) *r = t;
    else { tz_rule u = {0, 0, false, {0, 0, 0, 0}, {0, 0, 0, 0}}; *r = u; }
    return ok;
}

// ---- evaluation ----

// The day (days since 1970) of a Mm.w.d rule in year y
static int32_t rule_day(int32_t y, const tz_when* w) {
    const int32_t first = tz_days_from_civil(y, w->month, 1);
    const int32_t wd1 = ((first % 7) + 7 + 4) % 7;
    int32_t day = 1 + (w->wday - wd1 + 7) % 7 + (w->week - 1) * 7;
    const int32_t dim = tz_days_in_month(y, w->month);
    while (day > dim) day -= 7;                       // week 5 = the last one
    return first + day - 1;
}

static bool in_dst(const tz_rule* r, int64_t utc) {
    if (!r->has_dst) return false;
    tz_tm t;
    tz_secs_to_tm(utc + r->std_off, &t);
    const int64_t start = (int64_t)rule_day(t.year, &r->start) * 86400 + r->start.time - r->std_off;
    const int64_t end = (int64_t)rule_day(t.year, &r->end) * 86400 + r->end.time - r->dst_off;
    if (start < end) return utc >= start && utc < end;
    return !(utc >= end && utc < start);              // southern hemisphere
}

int64_t tz_utc_to_local(const tz_rule* r, int64_t utc, bool* dst) {
    const bool d = in_dst(r, utc);
    if (dst) *dst = d;
    return utc + (d ? r->dst_off : r->std_off);
}

int64_t tz_local_to_utc(const tz_rule* r, int64_t local) {
    if (r->has_dst) {
        const int64_t u = local - r->dst_off;
        if (in_dst(r, u)) return u;                   // a summer wall time (incl. the repeated hour)
    }
    return local - r->std_off;                        // standard time (a skipped hour lands later)
}
