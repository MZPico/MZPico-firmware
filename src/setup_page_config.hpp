#pragma once
// The Setup page "Config" (issue #59): where the settings are stored, and
// whole settings loaded into the unsaved changes. Four rows:
//
//   place      W_CHOICE: flash:/ or sd:/ - the next Save writes there
//   previous   W_ACTION: loads mzpico.bak of the volume in use
//   default    W_ACTION: loads the built-in ini, the WiFi network kept
//   check      W_ACTION: the ini check, a page of the Z80 program's own
//
// The rows need no ini text; what they show comes in `now`, which the unicard
// device fills before it builds the page, and it carries out the SETs too
// (UnicardDevice::draftConfig, unicard_draft.cpp).
#include "setup_form.hpp"

namespace cfgpage {

extern const char PAGE[];              // "Config": the label in the page list is the page's name

enum Place : uint8_t { NOWHERE = 0, SD = 1, FLASH = 2 };   // as CARDINFO byte 3
inline const char* place_name(uint8_t p) { return p == SD ? "sd:/" : p == FLASH ? "flash:/" : "-"; }

struct State {
    uint8_t used;           // the volume of the ini in use
    uint8_t target;         // where the next Save writes
    bool other_there;       // the other volume can be used (there is a card)
    bool previous;          // the volume in use has a mzpico.bak
    bool changes;           // settings are unsaved that loading others would replace
};
extern State now;

bool build(form::Header& h, form::Sink sink, void* user);

}  // namespace cfgpage
