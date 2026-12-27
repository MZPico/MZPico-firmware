// See ini_check.hpp: which mzpico.ini the next boot loads, and its check.
// FatFS only - tests/unicard_sim runs this file over its POSIX stub.
#include "ini_check.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "ff.h"
#include "setup_page_ramdisks.hpp"

static int stat_cb(void* ctx, const char* path, uint32_t* size) {
    FILINFO* fno = static_cast<FILINFO*>(ctx);   // the caller's: ~280 bytes with LFN
    const FRESULT r = f_stat(path, fno);
    if (r == FR_OK) {
        if (fno->fattrib & AM_DIR) return INI_STAT_DIR;
        *size = static_cast<uint32_t>(fno->fsize);
        return INI_STAT_FILE;
    }
    if (r == FR_NO_FILE) return INI_STAT_MISSING;
    if (r == FR_NO_PATH) return INI_STAT_NO_DIR;
    return INI_STAT_NO_VOLUME;                   // no card, no filesystem, unknown volume
}

enum { LOAD_OK, LOAD_MISSING, LOAD_TOO_BIG, LOAD_NO_MEMORY };

static int load(const char* path, FIL* f, FILINFO* fno, char** text, size_t* len) {
    if (f_stat(path, fno) != FR_OK || (fno->fattrib & AM_DIR)) return LOAD_MISSING;
    if (fno->fsize > INI_CHECK_MAX_FILE) return LOAD_TOO_BIG;
    const size_t sz = static_cast<size_t>(fno->fsize);
    char* in = static_cast<char*>(malloc(sz + 1));
    if (!in) return LOAD_NO_MEMORY;
    UINT br = 0;
    FRESULT r = f_open(f, path, FA_READ);
    if (r == FR_OK) { r = f_read(f, in, sz, &br); f_close(f); }
    if (r != FR_OK || br != sz) { free(in); return LOAD_MISSING; }   // boot cannot read it either
    in[sz] = 0;
    *text = in;
    *len = sz;
    return LOAD_OK;
}

static IniCheckRecord* record(IniCheckRecord* r, uint8_t sev, uint8_t code, const char* file) {
    memset(r, 0, sizeof(*r));
    r->severity = sev;
    r->code = code;
    strncpy(r->key, file, sizeof(r->key) - 1);   // the file, where a key would be
    return r;
}

int ini_check_run(void* fil, void* fno_, IniCheckRecord* out, int max, uint32_t held, const char* draft_path, const char* draft, const char* gone) {
    FIL* f = static_cast<FIL*>(fil);
    FILINFO* fno = static_cast<FILINFO*>(fno_);
    static IniCheckEnv env;              // not on the stack; core 1 only, never nested
    ini_check_env(env);
    env.stat = stat_cb;
    env.ctx = fno;

    // device_main1: sd:/mzpico.ini if it is there and iniparser takes it,
    // else flash:/mzpico.ini, else halt()
    static const char* const files[2] = { "sd:/mzpico.ini", "flash:/mzpico.ini" };
    int n = 0;                           // records about files boot refuses
    for (int i = 0; i < 2 && n < max - 1; i++) {
        if (gone && !strcasecmp(files[i], gone)) continue;
        char* text = nullptr;
        size_t len = 0;
        int l;
        if (draft && !strcasecmp(files[i], draft_path)) {
            // what Settings is about to save there; a copy, the check takes it apart
            len = strlen(draft);
            text = static_cast<char*>(malloc(len + 1));
            l = text ? LOAD_OK : LOAD_NO_MEMORY;
            if (text) memcpy(text, draft, len + 1);
        } else l = load(files[i], f, fno, &text, &len);
        if (l == LOAD_MISSING) continue;
        if (l == LOAD_NO_MEMORY) return INI_CHECK_NO_MEMORY;
        if (l == LOAD_TOO_BIG) {
            // boot reads it whatever its size; Settings and this check do not
            IniCheckRecord* r = record(&out[n++], INICHK_WARNING, INICHK_MORE, files[i]);
            snprintf(r->line1, sizeof(r->line1), "File above 16 KB");
            snprintf(r->line2, sizeof(r->line2), "it cannot be checked");
            return n;
        }
        // before the check: it takes the text apart
        env.ndisk = static_cast<uint8_t>(rdpage::ram_verdicts(text, held, env.disk));
        int bad_line = 0;
        bool too_long = false;
        const int k = ini_check(text, len, env, out + n, max - n, &bad_line, &too_long);
        free(text);
        if (k == INI_CHECK_NO_MEMORY) return k;
        if (k != INI_CHECK_SYNTAX) {
            // the earlier file (sd:/) was refused: this one is what boot uses
            for (int j = 0; j < n; j++)
                snprintf(out[j].line2, sizeof(out[j].line2), "%s is used", files[i]);
            return n + k;
        }
        IniCheckRecord* r = record(&out[n++], INICHK_ERROR, INICHK_SYNTAX, files[i]);
        snprintf(r->line1, sizeof(r->line1), too_long ? "Line %d is too long" : "Line %d is not key=value", bad_line);
        snprintf(r->line2, sizeof(r->line2), "the card will not start");
    }
    if (n == 0) {
        IniCheckRecord* r = record(&out[n++], INICHK_ERROR, INICHK_NO_INI, "");
        snprintf(r->line1, sizeof(r->line1), "No mzpico.ini found");
        snprintf(r->line2, sizeof(r->line2), "the card will not start");
    }
    return n;
}
