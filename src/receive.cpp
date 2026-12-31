// See receive.hpp
#include "receive.hpp"
#include "piece_file.hpp"
#include <atomic>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace rx {

constexpr uint32_t RING = 16 * 1024, RING_MIN = 4 * 1024;
constexpr uint32_t PIECE = 8 * 1024;        // written per poll()
constexpr uint32_t BEAT_MS = 15000;         // (looking for room on a big card may take seconds)
                                            // no poll() for so long: the page is not open any more
constexpr unsigned WRONG_CODES = 10;
constexpr unsigned WRONG_PAIR = 3;      // wrong codes for setting the web password, per session: then that is shut

typedef std::atomic<uint32_t> Word;

// Core 1's: session 0 = closed. Core 0 uses the ring only while seen ==
// session, and sets `seen` nowhere but in core0_poll(); so once seen == 0 the
// ring can go
static struct {
    Word session{0}, beat{0}, tail{0}, answered{0}, finished{0};
    uint8_t* ring;
    uint32_t cap;                           // a power of two
    char code[5];
    volatile uint8_t answer, result;
} one;

// Core 0's
static struct {
    Word seen{0}, request{0}, dropped{0}, head{0}, alarm{0};
    char name[NAME_LEN + 1];
    uint32_t size;
    bool replace, check;
    unsigned wrong, wrong_pair;
    bool code_sent, paired;     // this session's code came with a file / has set the password
} zero;

// ==================== core 1 ====================

struct Work {
    FIL f;                                  // ~600 bytes, and ~290: never on the core stack
    FILINFO info;
    bool opened, fixed;
    uint32_t req, size, done;
    char folder[PATH_LEN + 1], keep[PATH_LEN + 1], path[PATH_LEN + 1], temp[32];
};
static Work* w = nullptr;
static uint8_t* old_ring = nullptr;         // core 0 may still be in it
static uint32_t sessions = 0;
static unsigned files = 0;
static const char* reason = "";
static const char* last = "waiting";

bool running() { return w != nullptr; }
const char* why() { return reason; }
unsigned received() { return files; }

static void reap() {
    if (old_ring && !zero.seen.load()) { free(old_ring); old_ring = nullptr; }
}

// The 16 KB of a Receive that was ended go back to the heap once core 0 has
// seen its end - which is after stop() returned. Called at every command
// of the Unicard device (unicard.cpp, beside the firmware download's reap):
// until v0.8.0 they stayed until the next Receive or reset, and a cloud
// listing (26 KB) after a Receive answered "Out of memory".
void tidy() { reap(); }
bool holding() { return old_ring != nullptr; }

// The unfinished file goes
static void drop_file(bool tidy) {
    if (!w->opened) return;
    file_close(&w->f);
    w->opened = false;
    if (tidy) f_unlink(w->temp);
}

void stop(bool tidy) {
    reap();
    if (!w) return;
    one.session.store(0);
    drop_file(tidy);
    one.finished.store(zero.request.load());
    old_ring = one.ring;                    // start() needs it gone, so there is never a second one
    delete w;
    w = nullptr;
    reap();
}

bool start(const char* folder, const char* keep, bool fixed) {
    stop(true);
    files = 0;
    last = "waiting";
    // core 0 has to have seen that the last one is over
    if (old_ring || zero.seen.load()) { reason = "Still busy, try again"; return false; }
    w = new (std::nothrow) Work();
    if (w) one.ring = piece_buffer(RING, RING_MIN, &one.cap);
    if (!w || !one.ring) { delete w; w = nullptr; reason = "Not enough memory"; return false; }
    snprintf(w->folder, sizeof(w->folder), "%s", folder);
    snprintf(w->keep, sizeof(w->keep), "%s", keep);
    w->fixed = fixed;
    const char* colon = strchr(w->folder, ':');
    snprintf(w->temp, sizeof(w->temp), "%.*s:/mzpico-receive.tmp", colon ? (int)(colon - w->folder) : 0, w->folder);
    snprintf(one.code, sizeof(one.code), "%04u", (unsigned)(rx_random() % 10000));
    one.tail.store(zero.head.load());
    one.finished.store(zero.request.load());
    one.answered.store(zero.request.load());
    one.beat.store(rx_ms());
    if (!++sessions) sessions = 1;
    one.session.store(sessions);
    return true;
}

static bool name_ok(const char* n) {
    const size_t len = strlen(n);
    if (!len || n[0] == ' ' || n[len - 1] == '.' || n[len - 1] == ' ') return false;       // "." and ".." too
    for (; *n; n++) if (*n < 0x20 || *n > 0x7E || strchr("\"*/:<>?\\|", *n)) return false;
    return true;
}

// Would the file asked for be taken? Its path is in w->path then
static Answer look() {
    if (!name_ok(zero.name)) return BAD_NAME;
    const size_t n = strlen(w->folder);
    const char* slash = n && w->folder[n - 1] == '/' ? "" : "/";
    if (n + strlen(slash) + strlen(zero.name) > PATH_LEN) return TOO_LONG;
    strcpy(w->path, w->folder);
    strcat(strcat(w->path, slash), zero.name);
    if (!strcasecmp(w->path, w->temp)) return BAD_NAME;
    FRESULT r = f_stat(w->path, &w->info);
    if (r == FR_NO_FILE) return OK;
    if (r != FR_OK) return FAILED;
    if (w->fixed || (w->info.fattrib & (AM_DIR | AM_RDO))) return IN_USE;
    r = f_open(&w->f, w->path, FA_READ | FA_WRITE | FA_OPEN_EXISTING);
    if (r == FR_LOCKED) return IN_USE;
    if (r != FR_OK || file_close(&w->f) != FR_OK) return FAILED;
    if (!strcasecmp(w->path, w->keep)) return UNSAVED;
    return zero.replace ? OK : EXISTS;
}

static Answer begin() {
    const Answer a = look();
    if (a != OK) return a;
    if (f_open(&w->f, w->temp, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return FAILED;
    w->opened = true;
    const FRESULT r = file_room(&w->f, zero.size);
    if (r != FR_OK) { drop_file(true); return r == FR_DENIED ? FULL : FAILED; }
    if (zero.check) drop_file(true);        // there would be room
    return OK;
}

static Answer finish() {
    w->opened = false;
    if (file_close(&w->f) != FR_OK) { f_unlink(w->temp); return FAILED; }
    FRESULT r = f_unlink(w->path);
    if (r == FR_OK || r == FR_NO_FILE) r = f_rename(w->temp, w->path);
    if (r != FR_OK) { f_unlink(w->temp); return r == FR_LOCKED ? IN_USE : FAILED; }
    return OK;
}

static void over(Answer a) {
    one.result = a;
    one.finished.store(w->req);
    if (a == OK) { files++; last = nullptr; }
    else last = a == CLOSED ? "broken off" : "not stored";
}

void poll() {
    if (!w) return;
    one.beat.store(rx_ms());
    if (zero.alarm.load() == sessions) { stop(true); reason = "Too many wrong codes"; return; }
    if (!w->opened) {
        const uint32_t q = zero.request.load();
        if (q == one.finished.load()) return;
        w->req = q;
        if (zero.dropped.load() == q) { one.finished.store(q); return; }
        one.tail.store(zero.head.load());   // a file that failed left bytes behind
        const Answer a = begin();
        w->size = zero.size;
        w->done = 0;
        one.answer = a;
        // refused, or only checked: over with its answer
        if (!w->opened) { one.result = a; one.finished.store(q); }
        one.answered.store(q);
        if (w->opened && !w->size) over(finish());
        return;
    }
    if (zero.dropped.load() == w->req) { drop_file(true); over(CLOSED); return; }
    const uint32_t tail = one.tail.load(), left = w->size - w->done;
    uint32_t n = zero.head.load() - tail;
    // whole sectors, and no small writes, except for the end
    if (n < left && (n < one.cap / 4 || !(n &= ~511u))) return;
    const uint32_t at = tail & (one.cap - 1);
    if (n > one.cap - at) n = one.cap - at;
    if (n > PIECE) n = PIECE;
    UINT got = 0;
    if (n > left || f_write(&w->f, one.ring + at, n, &got) != FR_OK || got != n) {
        drop_file(true);
        over(FAILED);
        return;
    }
    one.tail.store(tail + n);
    w->done += n;
    if (w->done == w->size) over(finish());
}

void text(char out[29]) {
    if (!w) { snprintf(out, 29, "%s", reason); return; }
    if (w->opened) {
        const char* n = strrchr(w->path, '/');
        snprintf(out, 29, "%s  %.17s %u%%", one.code, n ? n + 1 : w->path, (unsigned)((uint64_t)w->done * 100 / (w->size ? w->size : 1)));
    } else if (last) snprintf(out, 29, "Code %s: %s", one.code, last);
    else snprintf(out, 29, "Code %s: %u file%s here", one.code, files, files == 1 ? "" : "s");
}

// ==================== core 0 ====================

void core0_poll() {
    const uint32_t s = one.session.load();
    if (s != zero.seen.load()) { zero.wrong = zero.wrong_pair = 0; zero.code_sent = zero.paired = false; zero.seen.store(s); }
}

bool is_open() {
    const uint32_t s = one.session.load();
    const uint32_t beat = one.beat.load();              // before the clock: core 1 may set it just now
    return s && s == zero.seen.load() && rx_ms() - beat < BEAT_MS;
}

bool code_ok(const char* code) {
    if (!is_open()) return false;
    // too many wrong ones: core 1 closes the page at its next poll, and
    // until then no code is right any more
    if (zero.alarm.load() == zero.seen.load()) return false;
    if (!strcmp(code, one.code)) { zero.code_sent = true; return true; }
    if (++zero.wrong >= WRONG_CODES) zero.alarm.store(zero.seen.load());
    return false;
}

// The same code as the key to the web password (rest_api.cpp, session:pair):
// it opens the whole card, so it gets far less than a file does.
//  - Three wrong codes in a session, on EITHER way in (a wrong code with a
//    file tells as much as one here), and this page sets no password any
//    more; files are still taken. Four digits and three tries: one chance in
//    3,333 for somebody on the network who is there while the page waits.
//  - Once per session, and not after the code came with a file: it travels
//    in the clear, and who heard it must not be able to set the password
//    with it.
bool pair_ok(const char* code) {
    if (!is_open() || zero.alarm.load() == zero.seen.load()) return false;
    if (zero.paired || zero.code_sent || zero.wrong + zero.wrong_pair >= WRONG_PAIR) return false;
    // right: and now it has been on the wire. If this request stores nothing
    // (the card is busy, the ini cannot be written), it is Start again
    if (!strcmp(code, one.code)) { zero.code_sent = true; return true; }
    zero.wrong_pair++;
    return false;
}

void pair_heard(const char* code) {
    if (is_open() && !strcmp(code, one.code)) zero.code_sent = true;
}

void pair_done() { zero.paired = true; }

bool ask(const char* name, uint32_t size, bool replace, bool check) {
    if (!is_open() || one.finished.load() != zero.request.load()) return false;
    zero.head.store((zero.head.load() + 511) & ~511u);     // whole sectors in the ring; core 1's tail follows
    snprintf(zero.name, sizeof(zero.name), "%s", strlen(name) > NAME_LEN ? "" : name);
    zero.size = size;
    zero.replace = replace;
    zero.check = check;
    zero.request.store(zero.request.load() + 1);
    return true;
}

Answer answer() {
    if (!is_open()) return CLOSED;
    return one.answered.load() == zero.request.load() ? (Answer)one.answer : WAIT;
}

Answer result() {
    if (one.finished.load() == zero.request.load() && one.session.load() == zero.seen.load() && zero.seen.load()) return (Answer)one.result;
    return is_open() ? WAIT : CLOSED;
}

uint32_t put(const uint8_t* p, uint32_t n) {
    if (!is_open()) return 0;
    const uint32_t head = zero.head.load(), room = one.cap - (head - one.tail.load());
    if (n > room) n = room;
    const uint32_t at = head & (one.cap - 1), first = n < one.cap - at ? n : one.cap - at;
    memcpy(one.ring + at, p, first);
    memcpy(one.ring, p + first, n - first);
    zero.head.store(head + n);
    return n;
}

void give_up() { zero.dropped.store(zero.request.load()); }

}  // namespace rx
