// The Unicard device as the web's jobs use it (web_job.hpp): core 1, inside
// the IDLE command - the Z80's own command is over and it waits for IDLE's
// answer, so the device's command state is free. What a job runs here is the
// device's own code, the same the FORM command runs: one engine, one draft.
//
// One editor at a time (docs/design/web-interface.md): the draft has an
// owner. This file takes and gives back the browser's ownership; the Z80's
// side is in onParamsComplete (errWEB), FORM PAGES and DISCARD.
#include "unicard.hpp"
#ifdef MZPICO_WEB_JOBS
#include "web_job.hpp"
#include "setup_form.hpp"
#include "wifi_secret.hpp"      // MZPICO_WIFI_SECRET: the conversion below
#include <cstdio>
#include <cstring>

uint8_t UnicardDevice::webSetupOpen() {
    if (draft_owner_ == DraftOwner::WEB) return WO_OK;
    if (draft_owner_ == DraftOwner::MZ || draft_open_) return WO_MZ;
    if (file_open_) return WO_FILE;         // the Z80 holds a file: its FIL is what the ini is read with
    updateDrop();
#ifdef MZPICO_WIFI_SECRET
    convertWifiPassword();                  // as FORM PAGES does: a plain password is scrambled in the file
    ff_res_ = FR_OK;
#endif
    draft_open_ = true;
    draft_owner_ = DraftOwner::WEB;
    publishSnapshot();
    return WO_OK;
}

void UnicardDevice::webSetupClose() {
    if (draft_owner_ != DraftOwner::WEB) return;
    draftDrop(false);
    draft_open_ = false;
    draft_owner_ = DraftOwner::NONE;
    updateDrop();
    publishSnapshot();
}

// ---- what web_job.cpp calls ----
namespace wjdev {

uint8_t setup_open() {
    UnicardDevice* d = UnicardDevice::theCard();
    return d ? d->webSetupOpen() : static_cast<uint8_t>(UnicardDevice::WO_FILE);
}

void setup_close() {
    UnicardDevice* d = UnicardDevice::theCard();
    if (d) d->webSetupClose();
}

// The page list of this board as JSON array elements: {"k":kind,"n":"name"},...
size_t setup_pages(char* out, size_t size) {
    static uint8_t recs[16 * form::PAGE_SIZE];
    const unsigned n = form::pages(recs, 16);
    size_t at = 0;
    for (unsigned i = 0; i < n && at + 40 < size; i++) {
        const uint8_t* r = recs + i * form::PAGE_SIZE;
        char name[form::PAGE_SIZE];
        memcpy(name, r + 1, form::PAGE_SIZE - 1);
        name[form::PAGE_SIZE - 1] = 0;
        at += static_cast<size_t>(snprintf(out + at, size - at, "%s{\"k\":%u,\"n\":\"%s\"}", i ? "," : "", static_cast<unsigned>(r[0]), name));
    }
    return at;
}

}  // namespace wjdev
#endif
