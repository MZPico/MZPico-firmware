#pragma once
// A firmware file picked in Setup (page "update"): opened, checked a piece per
// call - the Z80 stands still during a call, and a whole file takes seconds -
// and, once it is found good, kept as a job for the installer. One at a time,
// core 1 only; its memory (~8 KB) is there only between open() and drop().
#include <stdint.h>
#include "fw_image.hpp"
#include "fw_install.h"

namespace fwup {

enum State : uint8_t { IDLE = 0, CHECKING, READY };

struct Session {
    // false: refused, why() says it (at most 28 characters)
    bool open(const char* path);
    bool step();                        // state() is CHECKING: call again
    void drop();
    State state() const { return state_; }
    const char* why() const { return why_; }
    const char* path() const { return path_; }
    const char* version() const;        // of the checked file, "" = it has none
    uint8_t percent() const;
    fwup_job* job();                    // READY only, else nullptr
private:
    struct Work;
    bool fail(const char* why);
    Work* w_ = nullptr;
    State state_ = IDLE;
    char why_[29] = "";
    char path_[64] = "";
};

extern Session session;

}  // namespace fwup
