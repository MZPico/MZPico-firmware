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
#include "ini_edit.hpp"
#include "config.hpp"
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

// The web password's record (web_auth.hpp) into mzpico.ini, scrambled like
// the WiFi password. It is written to the FILE at once, whoever holds a draft:
// it is set from a browser with the Receive page's code, while Setup is open
// on the MZ-800 - and it is no setting of Setup's (not shown, not saved or
// discarded with the rest). A draft with unsaved text gets the same line, or
// its Save would take the key out of the file again.
uint8_t UnicardDevice::webPasswordStore(const char* record_text) {
#ifdef MZPICO_WIFI_SECRET
    if (file_open_) return WS_FILE;             // fil_ is what the ini is written with
    if (picoConfigPath.empty()) return WS_FAILED;
    static char enc[wifi_secret::ENC_LEN + 1];  // not on the core-1 stack
    if (!wifi_secret::encode(record_text, enc)) return WS_FAILED;
    // The draft first, the file after, and both or neither: a draft left
    // with the record of before would put the OLD password back into the
    // file at its Save
    if (draft_) {
        draftBegin();
        FRESULT r = draftKey("cloud", "web_password_enc", enc);
        if (r == FR_OK) r = ini_edit::file(fil_, fno_, picoConfigPath.c_str(), "cloud", "web_password_enc", enc);
        if (draftEnd(r) != FR_OK) return WS_FAILED;
    } else if (ini_edit::file(fil_, fno_, picoConfigPath.c_str(), "cloud", "web_password_enc", enc) != FR_OK) return WS_FAILED;
    // core 0 takes the record from the snapshot: what is checked from now on
    // is what the file holds, whatever became of the request that brought it
    snprintf(web_rec_, sizeof(web_rec_), "%s", record_text);
    web_seq_++;
    publishSnapshot();
    return WS_OK;
#else
    (void)record_text;
    return WS_FAILED;           // no WiFi, no web interface (a host test without the scrambling)
#endif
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

uint8_t web_password(const char* record_text) {
    UnicardDevice* d = UnicardDevice::theCard();
    return d ? d->webPasswordStore(record_text) : static_cast<uint8_t>(UnicardDevice::WS_FAILED);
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
