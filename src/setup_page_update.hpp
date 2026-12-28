#pragma once
// The Setup page "update" (issue #62), opened with CR on the Card page: a
// firmware file is picked from the SD card, checked and installed.
//
//   file      W_FILE: SET opens the file. Its answer is RES_MORE until the
//             whole file was checked: the Z80 sends the same SET again with
//             the value "+", so it can show how far it is
//   install   W_ACTION, there once a file was found good: SET arms the
//             installer, and the RESTART the Z80 sends then runs it
//             (fw_update.hpp)
//
// As on the Config page the rows need no ini text; what they show comes in
// `now`, filled by UnicardDevice::updateState (unicard_update.cpp).
#include "setup_form.hpp"

namespace updpage {

extern const char PAGE[];

struct State {
    const char* running;    // the version of this firmware
    const char* file;       // the picked file's path, "" = none
    const char* version;    // ... and what it holds
    bool sd;                // there is an SD card
    bool unsaved;           // Setup has unsaved changes, which a restart would lose
};
extern State now;

bool build(form::Header& h, form::Sink sink, void* user);

}  // namespace updpage
