// Swap two key lines of an ini section / rename a key where it stands: see
// ini_move.hpp. The line rules (what a section header and a key line are)
// are rewrite_ini's, so the two agree on every file.
#include "ini_move.hpp"
#include "ff_full.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace ini_move {

namespace {

struct Line {
    const char* p;      // its first byte
    const char* t;      // past the leading blanks
    size_t body;        // length without the line end
    size_t len;         // length with it
    bool header;        // a [section] line
};

// Walks the lines of in[0..end) and says which are inside [sec]
struct Walk {
    const char* p;
    const char* end;
    const char* sec;
    size_t seclen;
    bool in_sec = false;

    bool next(Line& l) {
        if (p >= end) return false;
        const char* nl = static_cast<const char*>(memchr(p, '\n', static_cast<size_t>(end - p)));
        l.p = p;
        l.len = nl ? static_cast<size_t>(nl - p + 1) : static_cast<size_t>(end - p);
        l.body = l.len;
        if (l.body && p[l.body - 1] == '\n') l.body--;
        if (l.body && p[l.body - 1] == '\r') l.body--;
        const char* be = p + l.body;
        const char* t = p;
        while (t < be && (*t == ' ' || *t == '\t')) t++;
        l.t = t;
        l.header = t < be && *t == '[';
        if (l.header) {
            // the name between the brackets, blanks trimmed as iniparser does
            const char* close = static_cast<const char*>(memchr(t, ']', static_cast<size_t>(be - t)));
            const char* nb = t + 1;
            while (close && nb < close && (*nb == ' ' || *nb == '\t')) nb++;
            const char* ne = close;
            while (close && ne > nb && (ne[-1] == ' ' || ne[-1] == '\t')) ne--;
            in_sec = close && static_cast<size_t>(ne - nb) == seclen && strncasecmp(nb, sec, seclen) == 0;
        }
        p += l.len;
        return true;
    }
};

// l defines exactly `key`: the name, optional blanks, '='
bool defines(const Line& l, const char* key, size_t keylen) {
    const char* be = l.p + l.body;
    const char* t = l.t;
    if (static_cast<size_t>(be - t) <= keylen || strncasecmp(t, key, keylen) != 0) return false;
    t += keylen;
    while (t < be && (*t == ' ' || *t == '\t')) t++;
    return t < be && *t == '=';
}

struct Def {
    const char* first = nullptr;   // the line that holds the key's place
    Line last{};                   // the line that holds its value
};

}  // namespace

FRESULT text(const char* in, size_t sz, const char* sec, Op op, const char* a, const char* b,
             const char* fileval, char** out, size_t* olen) {
    *out = nullptr;
    *olen = 0;
    if (!sec || !a || !b || !*sec || !*a || !*b || (op != SWAP && op != RENAME)) return FR_INVALID_PARAMETER;
    if (strchr(a, '=') || strchr(b, '=') || strpbrk(b, " \t\r\n[];#")) return FR_INVALID_PARAMETER;
    if (fileval && !*fileval) fileval = nullptr;
    if (fileval && strpbrk(fileval, "\r\n")) return FR_INVALID_PARAMETER;
    const size_t alen = strlen(a), blen = strlen(b), vlen = fileval ? strlen(fileval) : 0;
    const bool same = alen == blen && strncasecmp(a, b, alen) == 0;
    if (op == SWAP && (same || fileval)) return FR_INVALID_PARAMETER;

    Def da, db;
    Line l;
    for (Walk w{in, in + sz, sec, strlen(sec)}; w.next(l); ) {
        if (!w.in_sec || l.header) continue;
        if (defines(l, a, alen)) { if (!da.first) da.first = l.p; da.last = l; }
        else if (defines(l, b, blen)) { if (!db.first) db.first = l.p; db.last = l; }
    }
    if (!da.first || (op == SWAP && !db.first)) return FR_NO_FILE;
    if (op == RENAME && db.first) return FR_EXIST;

    const size_t cap = sz + blen + vlen + 8;       // a rename is the only growth
    char* o = static_cast<char*>(malloc(cap));
    if (!o) return FR_NOT_ENOUGH_CORE;
    size_t n = 0;
    bool ovf = false;
    auto emit = [&](const char* p, size_t len) { if (n + len <= cap) { memcpy(o + n, p, len); n += len; } else ovf = true; };
    for (Walk w{in, in + sz, sec, strlen(sec)}; w.next(l); ) {
        const bool is_a = w.in_sec && !l.header && defines(l, a, alen);
        const bool is_b = !is_a && op == SWAP && w.in_sec && !l.header && defines(l, b, blen);
        if (!is_a && !is_b) { emit(l.p, l.len); continue; }
        const Def& own = is_a ? da : db;
        if (l.p != own.first) continue;            // a later definition: its value moved to the first
        if (op == SWAP) {
            const Line& src = is_a ? db.last : da.last;
            emit(src.p, src.body);
        } else {
            const Line& src = da.last;
            const char* be = src.p + src.body;
            const char* rest = src.t + alen;       // after the key's name
            emit(src.p, static_cast<size_t>(src.t - src.p));
            emit(b, blen);
            if (fileval) {
                const char* v = rest;              // keep the spacing around '='
                while (v < be && *v != '=') v++;
                if (v < be) v++;
                while (v < be && (*v == ' ' || *v == '\t')) v++;
                emit(rest, static_cast<size_t>(v - rest));
                emit(fileval, vlen);
            } else emit(rest, static_cast<size_t>(be - rest));
        }
        emit(l.p + l.body, l.len - l.body);        // the place keeps its line end
    }
    if (ovf) { free(o); return FR_DENIED; }
    *out = o;
    *olen = n;
    return FR_OK;
}

FRESULT file(FIL& f, FILINFO& fno, const char* path, const char* sec, Op op, const char* a, const char* b,
             const char* fileval) {
    FRESULT r = f_stat(path, &fno);
    if (r != FR_OK) return r;
    if (fno.fsize > 16384) return FR_DENIED;       // as rewrite_ini
    const size_t sz = static_cast<size_t>(fno.fsize);
    char* in = static_cast<char*>(malloc(sz + 1));
    if (!in) return FR_NOT_ENOUGH_CORE;
    r = f_open(&f, path, FA_READ);
    if (r != FR_OK) { free(in); return r; }
    UINT br = 0;
    r = f_read(&f, in, sz, &br);
    f_close(&f);
    if (r != FR_OK || br != sz) { free(in); return r != FR_OK ? r : FR_DISK_ERR; }
    char* out = nullptr;
    size_t o = 0;
    r = text(in, sz, sec, op, a, b, fileval, &out, &o);
    const bool unchanged = r == FR_OK && o == sz && memcmp(in, out, sz) == 0;
    free(in);
    if (r != FR_OK) return r;
    if (unchanged) { free(out); return FR_OK; }
    char tmp[48];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    r = f_open(&f, tmp, FA_WRITE | FA_CREATE_ALWAYS);
    if (r != FR_OK) { free(out); return r; }
    UINT bw = 0;
    r = f_write(&f, out, o, &bw);
    const FRESULT rc = f_close(&f);
    free(out);
    if (r != FR_OK || bw != o) { f_unlink(tmp); return r != FR_OK ? r : ff_full(path); }
    if (rc != FR_OK) { f_unlink(tmp); return rc; }
    r = f_unlink(path);
    if (r != FR_OK && r != FR_NO_FILE) { f_unlink(tmp); return r; }
    return f_rename(tmp, path);
}

}  // namespace ini_move
