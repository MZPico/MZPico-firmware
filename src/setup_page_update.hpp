#pragma once
// The Setup page "update" (issues #62 and #63), opened with CR on the Card
// page: a firmware file is picked from the SD card or downloaded, checked and
// installed.
//
//   file      W_FILE: SET opens the file. Its answer is RES_MORE until the
//             whole file was checked: the Z80 sends the same SET again with
//             the value "+", so it can show how far it is
//   latest    W_ACTION, Pico W only: SET asks the server for the latest version
//   download  W_ACTION, there when that is a newer one: SET gets its file onto
//             the SD card and checks it. Both answer RES_MORE as `file` does,
//             and "" while they are at work (ESC) stops them
//   install   W_ACTION, there once a file was found good: SET arms the
//             installer, and the RESTART the Z80 sends then runs it
//             (fw_update.hpp)
//
// As on the Config page the rows need no ini text; what they show comes in
// `now`, filled by UnicardDevice::updateState (unicard_update.cpp).
#include "setup_form.hpp"
#include "fw_sign.hpp"

namespace updpage {

extern const char PAGE[];

struct State {
    const char* running;    // the version of this firmware
    const char* file;       // the picked file's path, "" = none
    const char* version;    // ... and what it holds
    fwsig::Result signature;
    bool sd;                // there is an SD card
    bool wifi;              // this board has WiFi
    bool keys;              // this firmware can check a signature
    const char* latest;     // the version the server has, "" = not asked
    bool newer;             // ... is newer than the running one
    bool unsaved;           // Setup has unsaved changes, which a restart would lose
};
extern State now;

bool build(form::Header& h, form::Sink sink, void* user);
uint8_t row_of(const char* key);       // of the page as it is now; 0 = not there

}  // namespace updpage
