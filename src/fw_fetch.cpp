// See fw_fetch.hpp
#include "fw_fetch.hpp"
#include "fw_image.hpp"
#include "fw_update.hpp"
#include <cloud_fs.hpp>            // <>: the host test of the protocol has its own
#include "ff.h"
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace fwup {

Fetch fetch;
Fetch::Work* Fetch::orphan_ = nullptr;
const char Fetch::FILE_PATH[] = "sd:/mzpico-update.uf2";
static const char TEMP_PATH[] = "sd:/mzpico-update.tmp";

constexpr uint32_t PIECE = 16 * 1024;           // less if the memory is short,
constexpr uint32_t PIECE_MIN = 4 * 1024;        // ... but whole SD card blocks
constexpr uint32_t RESERVE = 4 * 1024;          // for lwIP, as CLOUD_HEAP_RESERVE
constexpr uint32_t GIVE_UP_MS = 30000;          // without a new piece
constexpr uint32_t PAUSE_MS = 1000;             // before a failed request is repeated

struct Fetch::Work {
    CloudRawSink sink;
    volatile bool done;
    volatile int result;
    bool asked;                                 // core 0 has the request
    bool opened;
    FIL f;                                      // ~600 bytes: never on the core stack
    uint32_t pos;                               // of the file, written so far
    uint32_t want;                              // bytes of this piece
    uint32_t since_ms;                          // the last thing that worked
    uint32_t failed_ms;
    bool failed;
};

static void board(char* out, size_t n) {
    snprintf(out, n, "%s_%um%s", fw_mark.board == 2 ? "deluxe" : "frugal", fw_mark.flash_mb, fw_mark.wifi ? "_w" : "");
}

bool Fetch::newer() const { return latest_[0] && fwimg::newer(latest_, fw_mark.version); }

uint8_t Fetch::percent() const { return state_ == LOADING && size_ ? (uint8_t)((uint64_t)w_->pos * 100 / size_) : 0; }

// Core 0
void Fetch::done(void* ctx, int result, const char*) {
    Work* w = static_cast<Work*>(ctx);
    w->result = result;
    __asm volatile("" ::: "memory");
    w->done = true;                             // the last access: core 1 may free it now
}

void Fetch::reap() {
    if (!orphan_ || !orphan_->done) return;
    free(orphan_->sink.buffer);
    delete orphan_;
    orphan_ = nullptr;
}

void Fetch::cancel(bool tidy) {
    reap();
    state_ = IDLE;
    if (!w_) return;
    if (w_->opened) {
        f_close(&w_->f);
        w_->opened = false;
        if (tidy) f_unlink(TEMP_PATH);
    }
    if (w_->asked && !w_->done) orphan_ = w_;   // begin() lets no second one start
    else {
        free(w_->sink.buffer);
        delete w_;
    }
    w_ = nullptr;
}

bool Fetch::fail(const char* why) {
    cancel(true);
    snprintf(why_, sizeof(why_), "%s", why);
    return false;
}

bool Fetch::begin(uint32_t buffer) {
    cancel(true);
    if (orphan_) return fail("Still busy, try again");
    if (cloud_wifi_state() != CloudWifiState::CONNECTED) return fail("WiFi is not connected");
    w_ = new (std::nothrow) Work();
    if (!w_) return fail("Not enough memory");
    for (;; buffer /= 2) {
        w_->sink.buffer = static_cast<uint8_t*>(malloc(buffer));
        void* reserve = malloc(RESERVE);
        free(reserve);
        if (w_->sink.buffer && reserve) break;
        free(w_->sink.buffer);
        w_->sink.buffer = nullptr;
        if (buffer <= PIECE_MIN) return fail("Not enough memory");
    }
    w_->sink.capacity = buffer;
    w_->since_ms = fw_update_ms();
    return true;
}

// Hands the request for what is wanted now to core 0. While another request is
// not finished it is refused, and step() tries again
bool Fetch::ask() {
    char b[16], url[112];
    board(b, sizeof(b));
    if (state_ == LOOKING) snprintf(url, sizeof(url), "/firmware/latest?board=%s", b);
    else {
        w_->want = size_ - w_->pos < w_->sink.capacity ? size_ - w_->pos : w_->sink.capacity;
        snprintf(url, sizeof(url), "/firmware/file?board=%s&version=%s&from=%lu&len=%lu", b, latest_,
                 (unsigned long)w_->pos, (unsigned long)w_->want);
    }
    w_->done = false;
    w_->asked = cloud_submit_raw(url, &w_->sink, done, w_);
    return w_->asked;
}

bool Fetch::look() {
    forget();
    if (!begin(64)) return false;
    state_ = LOOKING;
    ask();
    return true;
}

bool Fetch::load() {
    if (!newer()) return fail("No newer version");
    if (!begin(PIECE)) return false;
    if (f_open(&w_->f, TEMP_PATH, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return fail("The SD card does not write");
    w_->opened = true;
    // room for all of it now, in one piece if there is one
    if (f_expand(&w_->f, size_, 1) != FR_OK) {
        if (f_lseek(&w_->f, size_) != FR_OK) return fail("The SD card has an error");
        if (f_tell(&w_->f) != size_) return fail("The SD card is full");
        if (f_lseek(&w_->f, 0) != FR_OK) return fail("The SD card has an error");
    }
    state_ = LOADING;
    ask();
    return true;
}

// "v0.9.0 1757696\n"; anything else is an error's text
bool Fetch::looked() {
    char* a = reinterpret_cast<char*>(w_->sink.buffer);
    a[w_->sink.length < w_->sink.capacity ? w_->sink.length : w_->sink.capacity - 1] = 0;
    char* sp = strchr(a, ' ');
    if (!sp || (size_t)(sp - a) >= sizeof(latest_)) return fail("No version for this board");
    *sp = 0;
    const unsigned long size = strtoul(sp + 1, nullptr, 10);
    // the same rule as newer(): a release's number and nothing else (it goes
    // into a request and onto the screen), and a size that can be a firmware's
    if (!fwimg::newer(a, "") || !size || size % fwimg::BLOCK || size / 2 > fw_mark.fs_base) return fail("No version for this board");
    strcpy(latest_, a);
    size_ = (uint32_t)size;
    cancel(false);
    return true;
}

bool Fetch::loaded() {
    UINT n = 0;
    if (f_write(&w_->f, w_->sink.buffer, w_->want, &n) != FR_OK || n != w_->want) return fail("The SD card does not write");
    w_->pos += n;
    w_->failed = false;
    w_->since_ms = fw_update_ms();
    if (w_->pos < size_) { ask(); return true; }
    w_->opened = false;
    if (f_close(&w_->f) != FR_OK) { f_unlink(TEMP_PATH); return fail("The SD card does not write"); }
    f_unlink(FILE_PATH);
    if (f_rename(TEMP_PATH, FILE_PATH) != FR_OK) { f_unlink(TEMP_PATH); return fail("The SD card does not write"); }
    cancel(false);
    return true;
}

bool Fetch::step() {
    if (!busy()) return false;
    if (w_->asked) {
        if (!w_->done) return true;             // core 0 ends every request, by a timeout at the latest
        __asm volatile("" ::: "memory");
        w_->asked = false;
        w_->failed = true;
        w_->failed_ms = fw_update_ms();
        if (state_ == LOOKING && !w_->result) return looked();
        if (state_ == LOADING && !w_->result && w_->sink.length == w_->want) return loaded();
    }
    // failed, or not taken: again, for a while
    if (cloud_wifi_state() != CloudWifiState::CONNECTED && state_ == LOOKING) return fail("WiFi is not connected");
    if (fw_update_ms() - w_->since_ms > GIVE_UP_MS) return fail("The server does not answer");
    if (w_->failed && fw_update_ms() - w_->failed_ms < PAUSE_MS) return true;
    w_->failed = false;
    ask();
    return true;
}

}  // namespace fwup
