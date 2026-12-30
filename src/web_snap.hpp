#pragma once
// The snapshot (docs/design/web-interface.md): what of core 1's state core 0
// may show at any time, also while a program runs and core 1 has no time for
// a job. Core 1 publishes it when it has the chance (every IDLE, a mount, a
// Z80 reset); core 0 reads a consistent copy.
#include <stddef.h>
#include <stdint.h>

namespace snap {

struct State {
    char mounts[256];       // as the MOUNTS command: "1:<path>\r2:\r...Q:<path>\r"
    uint8_t draft_open;     // Setup has unsaved changes open
    uint8_t draft_owner;    // whose: 0 nobody, 1 Setup on the MZ-800, 2 a browser
    // the web password's record as it was last stored in the ini (web_auth.hpp), and
    // a number that changes with every store: core 0 takes its record from here
    uint8_t web_seq;
    char web_rec[55];
};

void publish(const State& s);       // core 1; nothing happens when it is what is there
void read(State& out);              // core 0

}  // namespace snap
