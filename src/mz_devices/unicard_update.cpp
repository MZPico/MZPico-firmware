// The Setup page "update" (issue #62, setup_page_update.hpp): what the page
// shows, the file check - a piece per SET - and the arming of the installer.
#include "unicard.hpp"
#include "device.hpp"
#include "file.hpp"
#include "fw_session.hpp"
#include "fw_update.hpp"
#include "setup_page_update.hpp"
#include <stdio.h>
#include <string.h>
#include <strings.h>

void UnicardDevice::updateState() {
    updpage::State& s = updpage::now;
    const bool ready = fwup::session.state() == fwup::READY;
    s.running = fw_mark.version;
    s.file = ready ? fwup::session.path() : "";
    s.version = fwup::session.version();
    s.unsaved = draftPages() != 0;
    s.sd = false;
    for (uint8_t i = 0; i < device_count; i++) if (!strcasecmp(devices[i].name, "sd")) s.sd = true;
}

// Setup is left, or the Z80 was reset
void UnicardDevice::updateDrop() {
    fw_update_disarm();
    fwup::session.drop();
}

void UnicardDevice::updateSet(const char* key, const char* val, form::Plan& p) {
    fwup::Session& s = fwup::session;
    if (!draft_open_) { setError(uc::errBAD_PARAM); return; }
    if (!strcmp(key, "file")) {
        p.row = 0;
        bool ok;
        if (!strcmp(val, "+")) {
            if (s.state() != fwup::CHECKING) { setError(uc::errBAD_PARAM); return; }
            ok = s.step();
        } else {
            updateDrop();
            if (!val[0]) { form::pack_result(p, buf_); setOutput(buf_, form::RESULT_SIZE, false); return; }   // DEL in the picker: none
            ok = s.open(val);
        }
        if (!ok) { p.code = form::RES_NO; strcpy(p.msg, s.why()); }
        else if (s.state() == fwup::CHECKING) { p.code = form::RES_MORE; snprintf(p.msg, sizeof(p.msg), "Checking the file: %u%%", s.percent()); }
        else { p.row = 4; strcpy(p.msg, "The file is complete"); }     // the cursor on "Install"
    } else if (!strcmp(key, "install")) {
        p.row = 4;
        if (s.state() != fwup::READY) { setError(uc::errBAD_PARAM); return; }
        if (draftPages()) { p.code = form::RES_NO; strcpy(p.msg, "Save or discard first: Exit"); }
        else if (!fw_update_arm(s.job())) { p.code = form::RES_NO; strcpy(p.msg, "The SD card is not ready"); }
    } else { setError(uc::errBAD_PARAM); return; }
    form::pack_result(p, buf_);
    setOutput(buf_, form::RESULT_SIZE, false);
}
