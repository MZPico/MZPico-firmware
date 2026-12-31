#pragma once
// The Setup page "Receive" (issue #66, Pico W): files from a PC's browser onto
// the card. receive.hpp says how.
//
//   into   W_FILE: the folder they go to. For this session of Setup
//   start  W_ACTION: SET opens the card's web page for files. Its answer is
//          RES_MORE, and the "+" the Z80 sends then does the work, until ""
//          (ESC) ends it
//
// The rows need no ini text; what they show comes in `now`, filled by
// UnicardDevice::receiveState (unicard_receive.cpp).
#include "setup_form.hpp"

namespace rxpage {

extern const char PAGE[];

struct State {
    uint8_t ip[4];          // all 0: not connected
    const char* folder;
};
extern State now;

bool build(form::Header& h, form::Sink sink, void* user);
// connected: the address, the name, Into, Start; else: the notice, Into, Start
inline uint8_t row_into() { return now.ip[0] ? 2 : 1; }
inline uint8_t row_start() { return row_into() + 1; }

}  // namespace rxpage
