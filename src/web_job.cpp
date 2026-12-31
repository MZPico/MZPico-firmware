// Jobs for core 1: see web_job.hpp
#include "web_job.hpp"
#include "receive.hpp"      // rx_ms(): the clock both cores and the host tests have

#include <atomic>
#include <stdio.h>
#include <string.h>
#include "ff.h"

namespace wj {
namespace {

typedef std::atomic<uint32_t> Word;
// Every Word has one writer: load and store do (a fetch_add is a spin lock
// with the interrupts off on this processor, and is not needed)
inline void bump(Word& w) { w.store(w.load() + 1); }

// ---- written by core 0 ----
struct {
    Word req{0};            // the number of the job asked for; op and arg are written before it
    Word ack{0};            // the slice core 0 has sent
    Word dropped{0};        // the job core 0 gave up
    uint8_t op = OP_NONE;
    char arg[ARG];
} zero;

// ---- written by core 1 ----
struct {
    Word ready{0};          // the slice in buf (a new number per slice)
    Word finished{0};       // the job that is over
    Word idle_ms{0};        // the last IDLE, 0 = never
    Word done{0};           // jobs that ran to their end
    volatile uint16_t len = 0;
    volatile uint8_t kind = T_WAIT, err = E_OK;
    uint8_t buf[BUF];
} one;

// ---- core 0's own ----
bool c_active = false;      // from ask() until the end was sent, or the drop was seen

// ---- core 1's own: the job under way. No locals: the 4 KB stack ----
uint32_t k_job = 0;
uint8_t k_op = OP_NONE;
bool k_open = false, k_first = false, k_pending = false;
bool k_more = false;         // OP_FIELDS: a slice went out and more follow
unsigned k_row = 0;
DIR k_dir;
FILINFO k_fno;

// JSON text of s into out (room for 6 * strlen + 1); returns the length
size_t json_text(char* out, const char* s) {
    char* o = out;
    for (; *s; s++) {
        const unsigned char c = static_cast<unsigned char>(*s);
        if (c == '"' || c == '\\') { *o++ = '\\'; *o++ = static_cast<char>(c); }
        else if (c < 0x20) o += sprintf(o, "\\u%04x", c);
        else *o++ = static_cast<char>(c);
    }
    *o = 0;
    return static_cast<size_t>(o - out);
}

void k_close() {
    if (k_open) { f_closedir(&k_dir); k_open = false; }
    k_pending = false;
    k_more = false;
}

// The job is over for core 1; kind/err/len are what core 0 finds last
void k_finish(uint8_t kind, uint8_t err, size_t len) {
    k_close();
    one.len = static_cast<uint16_t>(len);
    one.err = err;
    one.kind = kind;
    if (kind == T_END) one.done.store(one.done.load() + 1);
    bump(one.ready);            // the slice first: len, kind and err are there when core 0 sees it
    one.finished.store(k_job);  // "over" after it: over WITHOUT a new slice means a reset (take())
    k_job = 0;
}

bool path_ok(const char* p) {
    return !strncmp(p, "sd:/", 4) || !strncmp(p, "flash:/", 7);
}

// OP_LIST: {"path":"sd:/x","entries":[{"n":"name","d":0,"s":123,"t":1234567},...]}
//   d: 1 a folder; s: bytes; t: the FAT date and time (date << 16 | time)
// One slice: entries until BUF has no room for one more.
void list_slice() {
    char* const b = reinterpret_cast<char*>(one.buf);
    size_t n = 0;
    if (!k_open) {
        if (!path_ok(zero.arg)) { k_finish(T_FAIL, E_PATH, 0); return; }
        const FRESULT r = f_opendir(&k_dir, zero.arg);
        if (r != FR_OK) { k_finish(T_FAIL, static_cast<uint8_t>(r), 0); return; }
        k_open = true;
        k_first = true;
        n += static_cast<size_t>(sprintf(b + n, "{\"path\":\""));
        n += json_text(b + n, zero.arg);
        n += static_cast<size_t>(sprintf(b + n, "\",\"entries\":["));
    }
    for (;;) {
        if (!k_pending) {
            const FRESULT r = f_readdir(&k_dir, &k_fno);
            if (r != FR_OK) { k_finish(T_FAIL, static_cast<uint8_t>(r), 0); return; }
            if (!k_fno.fname[0]) {
                n += static_cast<size_t>(sprintf(b + n, "]}\n"));
                k_finish(T_END, E_OK, n);
                return;
            }
            k_pending = true;
        }
        // the longest entry: a name of FF_LFN_BUF bytes, every one escaped
        if (n + 6 * strlen(k_fno.fname) + 64 > BUF) break;
        n += static_cast<size_t>(sprintf(b + n, "%s{\"n\":\"", k_first ? "" : ","));
        n += json_text(b + n, k_fno.fname);
        n += static_cast<size_t>(sprintf(b + n, "\",\"d\":%d,\"s\":%llu,\"t\":%lu}",
                                         (k_fno.fattrib & AM_DIR) ? 1 : 0, static_cast<unsigned long long>(k_fno.fsize),
                                         (static_cast<unsigned long>(k_fno.fdate) << 16) | k_fno.ftime));
        k_first = false;
        k_pending = false;
    }
    one.len = static_cast<uint16_t>(n);
    one.kind = T_DATA;
    bump(one.ready);
}

}  // namespace

// ==================== core 1 ====================

void core1_idle() {
    uint32_t now = rx_ms();
    one.idle_ms.store(now ? now : 1);

    const uint32_t req = zero.req.load();
    if (!k_job) {
        if (req == one.finished.load()) return;         // nothing asked for
        if (zero.dropped.load() == req) { one.finished.store(req); return; }    // given up before it began
        k_job = req;
        k_op = zero.op;
        k_open = k_pending = false;
        one.kind = T_WAIT;      // nothing of the job before is taken for this one's
        one.err = E_OK;
    }
    if (zero.dropped.load() == k_job) {                 // nobody wants it any more
        k_close();
        one.finished.store(k_job);
        k_job = 0;
        return;
    }
    if (one.ready.load() != zero.ack.load()) return;    // core 0 still has the last slice
    switch (k_op) {
    case OP_LIST: list_slice(); break;
    case OP_SETUP_OPEN: {
        static const char* const WHY[] = {
            "{\"ok\":true}\n",
            "{\"ok\":false,\"error\":\"mz\",\"text\":\"Setup is open on the MZ-800\"}\n",
            "{\"ok\":false,\"error\":\"file\",\"text\":\"The MZ-800 has a file open: try again\"}\n",
        };
        const uint8_t r = wjdev::setup_open();
        const char* a = WHY[r < 3 ? r : 2];
        strcpy(reinterpret_cast<char*>(one.buf), a);
        k_finish(T_END, E_OK, strlen(a));
        break;
    }
    case OP_SETUP_CLOSE:
        wjdev::setup_close();
        strcpy(reinterpret_cast<char*>(one.buf), "{\"ok\":true}\n");
        k_finish(T_END, E_OK, 12);
        break;
    case OP_WEB_PASSWORD: {
        static const char* const SAID[] = {
            "{\"ok\":true}\n",
            "{\"ok\":false,\"error\":\"file\",\"text\":\"The MZ-800 has a file open: try again\"}\n",
            "{\"ok\":false,\"error\":\"storage\",\"text\":\"The card could not write its ini\"}\n",
        };
        const uint8_t r = wjdev::web_password(zero.arg);
        const char* a = SAID[r < 3 ? r : 2];
        strcpy(reinterpret_cast<char*>(one.buf), a);
        k_finish(T_END, E_OK, strlen(a));
        break;
    }
    case OP_FORM:
        k_finish(T_END, E_OK, wjdev::form(zero.arg, reinterpret_cast<char*>(one.buf), BUF));
        break;
    case OP_FIELDS: {
        // k_more: not the first slice (k_row says where the next begins)
        if (!k_more) k_row = 0;
        bool end = false;
        const size_t n = wjdev::fields(zero.arg, &k_row, reinterpret_cast<char*>(one.buf), BUF, &end);
        k_more = !end;
        if (end) { k_finish(T_END, E_OK, n); break; }
        one.len = static_cast<uint16_t>(n);
        one.kind = T_DATA;
        bump(one.ready);
        break;
    }
    case OP_SETUP_PAGES: {
        char* const b = reinterpret_cast<char*>(one.buf);
        size_t n = static_cast<size_t>(sprintf(b, "{\"ok\":true,\"pages\":["));
        n += wjdev::setup_pages(b + n, BUF - n - 8);
        n += static_cast<size_t>(sprintf(b + n, "]}\n"));
        k_finish(T_END, E_OK, n);
        break;
    }
    default: k_finish(T_FAIL, E_PATH, 0); break;
    }
}

void core1_tidy() {
    if (!k_job || zero.dropped.load() != k_job) return;
    k_close();
    one.finished.store(k_job);
    k_job = 0;
}

void core1_reset() {
    if (!k_job) {
        // asked for but not begun: it belonged to the session that ended
        const uint32_t req = zero.req.load();
        if (req != one.finished.load()) one.finished.store(req);
        return;
    }
    // the slice core 0 may be sending stays as it is: only the end is new
    k_close();
    one.finished.store(k_job);
    k_job = 0;
}

// ==================== core 0 ====================

bool mz_polling() {
    const uint32_t t = one.idle_ms.load();
    return t && rx_ms() - t < POLLING_MS;
}

bool busy() {
    if (c_active && zero.dropped.load() == zero.req.load() && one.finished.load() == zero.req.load()) c_active = false;
    return c_active;
}

bool ask(Op op, const char* arg) {
    if (busy() || strlen(arg) >= ARG) return false;
    zero.op = op;
    strcpy(zero.arg, arg);
    // core 1 is between jobs here (busy() saw the last one over): a slice
    // of a job that was given up may still be unacknowledged - it is now
    zero.ack.store(one.ready.load());
    c_active = true;
    bump(zero.req);             // last: core 1 reads op and arg after it sees this
    return true;
}

Take take(const uint8_t** data, size_t* len) {
    if (!c_active) return T_WAIT;
    // "over" is read BEFORE "a slice is ready": core 1 publishes the last
    // slice first and "over" after it, so over-and-no-slice, read in this
    // order, can only be a job that ended without one (a Z80 reset)
    const bool over = one.finished.load() == zero.req.load();
    if (one.ready.load() == zero.ack.load()) {
        if (over) { c_active = false; *data = one.buf; *len = 0; return T_FAIL; }
        return T_WAIT;
    }
    *data = one.buf;
    *len = one.len;
    return static_cast<Take>(one.kind);
}

void sent() {
    const uint8_t kind = one.kind;
    zero.ack.store(one.ready.load());
    if (kind != T_DATA) c_active = false;
}

void drop() {
    if (!c_active) return;
    zero.ack.store(one.ready.load());
    zero.dropped.store(zero.req.load());
    busy();
}

uint8_t error() {
    return one.finished.load() == zero.req.load() && one.kind != T_FAIL ? static_cast<uint8_t>(E_RESET) : one.err;
}

uint32_t jobs_done() {
    return one.done.load();
}

}  // namespace wj
