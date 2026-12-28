#pragma once
// A firmware file picked in Setup (page "update"): opened, checked a piece per
// call - the Z80 stands still during a call, and a whole file takes seconds -
// and, once it is found good, kept as a job for the installer. One at a time,
// core 1 only; its memory (~8 KB) is there only between open() and drop().
//
// A file from the SD card may be unsigned, Setup says what it is. A downloaded
// one (open() with the version that was offered) has to have a good signature
// and exactly that version: the way it came is not trusted.
#include <stdint.h>
#include "fw_image.hpp"
#include "fw_sign.hpp"
#include "fw_install.h"

namespace fwup {

enum State : uint8_t { IDLE = 0, CHECKING, READY };

struct Session {
    // false: refused, why() says it (at most 28 characters)
    // offered: a downloaded file. It needs a good signature and that version;
    // then it is renamed to keep_as, and else it is deleted
    bool open(const char* path, const char* offered = nullptr, const char* keep_as = nullptr);
    bool step();                        // state() is CHECKING: call again
    void drop(bool tidy = false);       // tidy: a downloaded file that is not checked yet is deleted
    State state() const { return state_; }
    const char* why() const { return why_; }
    const char* path() const { return path_; }
    const char* version() const;        // of the checked file, "" = it has none
    fwsig::Result signature() const { return state_ == READY ? signature_ : fwsig::NONE; }
    bool verifying() const;             // the file is read, its signature is being checked
    uint8_t percent() const;
    fwup_job* job();                    // READY only, else nullptr
private:
    struct Work;
    bool fail(const char* why);
    bool finish();
    Work* w_ = nullptr;
    State state_ = IDLE;
    char why_[29] = "";
    char path_[64] = "";
    char offered_[32] = "";
    const char* keep_as_ = nullptr;     // until the check is over
    fwsig::Result signature_ = fwsig::NONE;
};

extern Session session;

}  // namespace fwup
