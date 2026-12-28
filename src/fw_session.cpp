// See fw_session.hpp. FatFS only; where a piece of the file lies on the SD
// card is asked in fw_lba.cpp (the host test of the protocol has no FAT).
#include "fw_session.hpp"
#include "fw_lba.hpp"
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace fwup {

Session session;

struct Session::Work {
    FIL f;                              // ~600 bytes: never on the 4 KB core stack
    bool opened;
    fwimg::Checker check;
    fwsig::Verify verify;
    bool read;                          // the whole file; verify is at work
    fwup_job job;                       // its sector buffer is the read buffer while checking
};

const char* Session::version() const { return state_ == READY ? w_->check.version() : ""; }

uint8_t Session::percent() const {
    return !w_ || !w_->check.blocks() ? 0 : (uint8_t)(w_->check.done() * 100 / w_->check.blocks());
}

bool Session::verifying() const { return state_ == CHECKING && w_->read; }

fwup_job* Session::job() { return state_ == READY ? &w_->job : nullptr; }

void Session::drop(bool tidy) {
    if (w_) {
        if (w_->opened) f_close(&w_->f);
        delete w_;
    }
    w_ = nullptr;
    state_ = IDLE;
    if (tidy && keep_as_) f_unlink(path_);
    keep_as_ = nullptr;
    path_[0] = 0;
    offered_[0] = 0;
}

bool Session::fail(const char* why) {
    drop(true);
    snprintf(why_, sizeof(why_), "%s", why);
    return false;
}

bool Session::open(const char* path, const char* offered, const char* keep_as) {
    drop();
    // the installer reads the SD card itself; flash:/ is no place to read from
    // while the flash is written
    if (strncasecmp(path, "sd:/", 4)) return fail("Pick it from the SD card");
    if (strlen(path) >= sizeof(path_)) return fail("The path is too long");
    strcpy(path_, path);
    keep_as_ = keep_as;
    w_ = new (std::nothrow) Work();
    if (!w_) return fail("Not enough memory");
    if (f_open(&w_->f, path, FA_READ) != FR_OK) return fail("The file does not open");
    w_->opened = true;
    if ((uint64_t)f_size(&w_->f) > 0x7FFFFFFF) return fail(fwimg::text(fwimg::NOT_UF2));
    if (const fwimg::Err e = w_->check.begin(fw_mark, (uint32_t)f_size(&w_->f))) return fail(fwimg::text(e));
    if (offered) snprintf(offered_, sizeof(offered_), "%s", offered);
    state_ = CHECKING;
    return true;
}

bool Session::step() {
    if (state_ != CHECKING) return state_ == READY;
    fwimg::Checker& c = w_->check;
    fwup_job& j = w_->job;
    if (w_->read) return w_->verify.step() ? finish() : true;
    const uint32_t chunk = lba_chunk(w_->f, FWUP_SECTOR / fwimg::BLOCK);
    for (uint32_t left = 128; left && c.done() < c.blocks(); ) {       // 64 KB a call
        uint32_t n = c.blocks() - c.done();
        if (n > chunk) n = chunk;
        UINT got = 0;
        if (f_read(&w_->f, j.sector, n * fwimg::BLOCK, &got) != FR_OK || got != n * fwimg::BLOCK) return fail("The SD card has an error");
        const uint32_t lba = lba_of(w_->f, c.done());
        fwup_extent* x = j.extents ? &j.ext[j.extents - 1] : nullptr;
        if (x && x->lba + x->blocks == lba) x->blocks += n;
        else {
            if (j.extents == FWUP_EXTENTS) return fail("In too many pieces: copy it");
            j.ext[j.extents++] = { lba, n };
        }
        for (uint32_t i = 0; i < n; i++)
            if (const fwimg::Err e = c.block(j.sector + i * fwimg::BLOCK)) return fail(fwimg::text(e));
        left -= n < left ? n : left;
    }
    if (c.done() < c.blocks()) return true;
    if (f_size(&w_->f) % fwimg::BLOCK) return fail(fwimg::text(fwimg::INCOMPLETE));
    if (const fwimg::Err e = c.finish()) return fail(fwimg::text(e));
    f_close(&w_->f);
    w_->opened = false;
    j.blocks = c.blocks();
    j.crc = c.crc();
    w_->read = true;
    w_->verify.begin(c.digest(), c.signature());
    return true;
}

// The signature is checked too
bool Session::finish() {
    signature_ = w_->verify.result();
    if (signature_ == fwsig::NO_MEMORY) return fail("Not enough memory");
    if (offered_[0]) {
        if (signature_ != fwsig::GOOD) return fail("Refused: no good signature");
        if (strcmp(offered_, w_->check.version())) return fail("Refused: another version");
    }
    if (keep_as_) {
        // the installer goes by the file's place on the card, which stays
        f_unlink(keep_as_);
        if (f_rename(path_, keep_as_) != FR_OK) return fail("The SD card does not write");
        strcpy(path_, keep_as_);
        keep_as_ = nullptr;
    }
    state_ = READY;
    return true;
}

}  // namespace fwup
