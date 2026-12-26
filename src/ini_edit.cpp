// One key of the ini changed, and the ini file read and written: see
// ini_edit.hpp.
#include "ini_edit.hpp"
#include "ff_full.hpp"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace ini_edit {

// t starts a definition of exactly `key`: the name, optional blanks, '='
// ("wifi_ssid backup=x" is another key to iniparser)
static bool key_line(const char* t, const char* key, size_t keylen) {
    if (strncasecmp(t, key, keylen) != 0) return false;
    t += keylen;
    while (*t == ' ' || *t == '\t') t++;
    return *t == '=';
}

FRESULT set(const char* in, const char* sec, const char* key, const char* val, char** text, size_t* olen) {
    *text = nullptr;
    size_t seclen = strlen(sec), keylen = strlen(key), vallen = strlen(val);
    size_t cap = strlen(in) + seclen + keylen + vallen + 24;
    for (const char* p = in; (p = strchr(p, '\n')); p++) cap++;   // a blank line of the section ends in CR LF afterwards
    char* out = static_cast<char*>(malloc(cap + 1));
    if (!out) return FR_NOT_ENOUGH_CORE;
    size_t o = 0;
    unsigned blanks = 0;                                 // blank lines held back inside the section
    bool ovf = false, in_sec = false, done = false, seen = false;
    auto emit = [&](const char* p, size_t n) { if (o + n <= cap) { memcpy(out + o, p, n); o += n; } else ovf = true; };
    auto flush_blanks = [&]() { while (blanks) { emit("\r\n", 2); blanks--; } };
    auto emit_kv = [&]() {
        if (vallen) {
            if (o && out[o - 1] != '\n') emit("\r\n", 2);   // a last line without its newline
            emit(key, keylen); emit("=", 1); emit(val, vallen); emit("\r\n", 2);
        }
        done = true;
    };
    // key "*" with no value deletes the whole section: its header, keys
    // and comments, plus the comment block right above its header (in the
    // default ini those describe the section below them); comments at its
    // end head the next section and stay
    const bool del_sec = keylen == 1 && key[0] == '*' && !vallen;
    if (del_sec) done = true;
    size_t run = SIZE_MAX;            // output offset where the latest comment/blank run began
    const char* pend = nullptr;       // deleted section: start of its trailing comment run
    for (const char* p = in; *p; ) {
        const char* nl = strchr(p, '\n');
        size_t len = nl ? static_cast<size_t>(nl - p + 1) : strlen(p);
        const char* t = p;
        while (*t == ' ' || *t == '\t') t++;
        if (del_sec) {
            const bool comment = *t == ';' || *t == '#' || *t == '\r' || *t == '\n' || *t == 0;
            if (*t == '[') {
                const char* close = strchr(t, ']');
                const char* nb = t + 1;
                while (close && nb < close && (*nb == ' ' || *nb == '\t')) nb++;
                const char* ne = close;
                while (close && ne > nb && (ne[-1] == ' ' || ne[-1] == '\t')) ne--;
                const bool hit = close && static_cast<size_t>(ne - nb) == seclen && strncasecmp(nb, sec, seclen) == 0;
                if (in_sec && pend) emit(pend, static_cast<size_t>(p - pend));
                pend = nullptr;
                in_sec = hit;
                if (hit) { seen = true; if (run != SIZE_MAX) o = run; }
                else emit(p, len);
                run = SIZE_MAX;
            } else if (in_sec) {
                if (!comment) pend = nullptr;
                else if (!pend) pend = p;
            } else {
                // only an unbroken block of comment lines right above the
                // header goes with it: a blank line ends the block
                if (*t != ';' && *t != '#') run = SIZE_MAX;
                else if (run == SIZE_MAX) run = o;
                emit(p, len);
            }
            p += len;
            continue;
        }
        if (*t == '[') {
            if (in_sec && !done) emit_kv();             // new key goes before the section's trailing blank lines
            flush_blanks();
            // the name between the brackets, blanks trimmed as iniparser does
            const char* close = strchr(t, ']');
            const char* nb = t + 1;
            while (close && nb < close && (*nb == ' ' || *nb == '\t')) nb++;
            const char* ne = close;
            while (close && ne > nb && (ne[-1] == ' ' || ne[-1] == '\t')) ne--;
            in_sec = close && static_cast<size_t>(ne - nb) == seclen && strncasecmp(nb, sec, seclen) == 0;
            if (in_sec) seen = true;
            emit(p, len);
        } else if (in_sec && (*t == '\r' || *t == '\n' || *t == 0)) {
            blanks++;
        } else if (in_sec && key_line(t, key, keylen)) {
            // the first definition is replaced (or dropped), later ones are
            // dropped: iniparser uses the LAST one, which would win otherwise
            flush_blanks();
            if (!done) emit_kv();
        } else {
            flush_blanks();
            emit(p, len);
        }
        p += len;
    }
    // a deleted LAST section: its trailing comments (the default ini's
    // commented-out templates) stay, as they do before a following section
    if (del_sec && in_sec && pend) {
        // no doubled blank line: the one before the deleted header stayed
        const bool blank_end = o >= 2 && out[o - 1] == '\n' && (out[o - 2] == '\n' || (o >= 3 && out[o - 2] == '\r' && out[o - 3] == '\n'));
        while (blank_end && (*pend == '\r' || *pend == '\n')) pend++;
        emit(pend, strlen(pend));
    }
    if (in_sec && !done) emit_kv();
    flush_blanks();
    if (!seen && vallen) {
        if (o && out[o - 1] != '\n') emit("\r\n", 2);
        emit("[", 1); emit(sec, seclen); emit("]\r\n", 3);
        emit_kv();
    }
    if (ovf) { free(out); return FR_DENIED; }
    out[o] = 0;
    *text = out;
    if (olen) *olen = o;
    return FR_OK;
}

FRESULT load(FIL& f, FILINFO& fno, const char* path, char** text, size_t* len) {
    *text = nullptr;
    FRESULT r = f_stat(path, &fno);
    if (r != FR_OK) return r;
    if (fno.fsize > MAX_FILE) return FR_DENIED;
    const size_t sz = static_cast<size_t>(fno.fsize);
    char* in = static_cast<char*>(malloc(sz + 1));
    if (!in) return FR_NOT_ENOUGH_CORE;
    UINT br = 0;
    r = f_open(&f, path, FA_READ);
    if (r == FR_OK) { r = f_read(&f, in, sz, &br); f_close(&f); }
    if (r != FR_OK || br != sz) { free(in); return r != FR_OK ? r : FR_DISK_ERR; }
    in[sz] = 0;
    *text = in;
    if (len) *len = sz;
    return FR_OK;
}

// The whole text into a new file; anything but FR_OK leaves none behind
static FRESULT put(FIL& f, const char* path, const char* text, size_t len) {
    FRESULT r = f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS);
    if (r != FR_OK) return r;
    UINT bw = 0;
    r = f_write(&f, text, len, &bw);
    const FRESULT rc = f_close(&f);
    if (r == FR_OK) r = bw != len ? ff_full(path) : rc;
    if (r != FR_OK) f_unlink(path);
    return r;
}

// Is there room for len bytes once a file of `gone` bytes is deleted?
static bool room_without(const char* path, size_t len, FSIZE_t gone) {
    DWORD n = 0;
    FATFS* fs = nullptr;
    if (f_getfree(path, &n, &fs) != FR_OK || !fs) return false;
    const uint32_t cl = fs->csize * 512u;
    return n + (static_cast<uint32_t>(gone) + cl - 1) / cl >= (static_cast<uint32_t>(len) + cl - 1) / cl;
}

void bak_path(const char* path, char* out) {
    const size_t n = strlen(path);
    snprintf(out, PATH_MAX_LEN, "%.*s.bak", static_cast<int>(n > 4 ? n - 4 : n), path);
}

// path -> old; what has that name goes
static FRESULT move_over(const char* path, const char* old) {
    const FRESULT r = f_unlink(old);
    return r != FR_OK && r != FR_NO_FILE ? r : f_rename(path, old);
}

FRESULT store(FIL& f, FILINFO& fno, const char* path, const char* text, size_t len, bool keep) {
    char tmp[PATH_MAX_LEN], old[PATH_MAX_LEN];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (keep) bak_path(path, old); else snprintf(old, sizeof(old), "%s.old", path);
    FRESULT r = f_stat(path, &fno);
    if (r != FR_OK && r != FR_NO_FILE) return r;
    // without the file the old copy stays as it is: after an attempt that
    // broke off it is the only complete one
    const bool had = r == FR_OK;
    r = put(f, tmp, text, len);
    if (r == ff_full(path) && had && f_stat(old, &fno) == FR_OK && room_without(path, len, fno.fsize)) {
        // the old copy is replaced in a moment anyway: its room now
        r = f_unlink(old);
        if (r == FR_OK) r = put(f, tmp, text, len);
    }
    if (r != FR_OK) return r;
    if (had) {
        r = move_over(path, old);
        if (r != FR_OK) { f_unlink(tmp); return r; }
    }
    r = f_rename(tmp, path);
    if (r != FR_OK) {
        // back to the old file; tmp stays if that fails as well
        if (!had || f_rename(old, path) == FR_OK) f_unlink(tmp);
        return r;
    }
    if (had && !keep) f_unlink(old);
    return FR_OK;
}

FRESULT retire(FILINFO& fno, const char* path) {
    const FRESULT r = f_stat(path, &fno);
    if (r != FR_OK) return r == FR_NO_FILE ? FR_OK : r;
    char old[PATH_MAX_LEN];
    bak_path(path, old);
    return move_over(path, old);
}

FRESULT file(FIL& f, FILINFO& fno, const char* path, const char* sec, const char* key, const char* val) {
    char* in;
    char* out;
    size_t len;
    FRESULT r = load(f, fno, path, &in, nullptr);
    if (r != FR_OK) return r;
    r = set(in, sec, key, val, &out, &len);
    free(in);
    if (r != FR_OK) return r;
    r = len > MAX_FILE ? FR_DENIED : store(f, fno, path, out, len, false);   // load() would refuse it from then on
    free(out);
    return r;
}

}  // namespace ini_edit
