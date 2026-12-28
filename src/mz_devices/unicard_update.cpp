// The Setup page "update" (issues #62 and #63, setup_page_update.hpp): what
// the page shows, the file check and the download - a piece per SET - and the
// arming of the installer.
#include "unicard.hpp"
#include "device.hpp"
#include "file.hpp"
#include "cloud_fs.hpp"
#include "fw_fetch.hpp"
#include "receive.hpp"
#include "fw_session.hpp"
#include "fw_update.hpp"
#include "setup_page_update.hpp"
#include <stdio.h>
#include <string.h>
#include <strings.h>

using fwup::fetch;

void UnicardDevice::updateState() {
    updpage::State& s = updpage::now;
    const bool ready = fwup::session.state() == fwup::READY;
    s.running = fw_mark.version;
    s.file = ready ? fwup::session.path() : "";
    s.version = fwup::session.version();
    s.signature = fwup::session.signature();
    s.unsaved = draftPages() != 0;
    s.wifi = cloud_wifi_state() != CloudWifiState::NOT_SUPPORTED;
    s.keys = fwsig::have_keys();
    s.latest = fetch.latest();
    s.newer = fetch.newer();
    s.sd = false;
    for (uint8_t i = 0; i < device_count; i++) if (!strcasecmp(devices[i].name, "sd")) s.sd = true;
}

// Setup is left, or the Z80 was reset
void UnicardDevice::updateDrop() {
    fw_update_disarm();
    fetch.cancel(false);
    rx::stop(false);
    fwup::session.drop();
}

// One more piece of the file check: what it says to the Z80
static void check_more(bool ok, form::Plan& p) {
    fwup::Session& s = fwup::session;
    if (!ok) { p.code = form::RES_NO; strcpy(p.msg, s.why()); return; }
    if (s.state() == fwup::CHECKING) {
        p.code = form::RES_MORE;
        if (s.verifying()) strcpy(p.msg, "Checking the signature");
        else snprintf(p.msg, sizeof(p.msg), "Checking the file: %u%%", s.percent());
        return;
    }
    strcpy(p.msg, s.signature() == fwsig::BAD ? "The signature is NOT VALID" : "The file is complete");
}

static void fetch_more(form::Plan& p) {
    p.code = form::RES_MORE;
    if (fetch.state() == fwup::Fetch::LOOKING) strcpy(p.msg, "Asking the server");
    else snprintf(p.msg, sizeof(p.msg), "Downloading: %u%%", fetch.percent());
}

void UnicardDevice::updateSet(const char* key, const char* val, form::Plan& p) {
    fwup::Session& s = fwup::session;
    if (!draft_open_) { setError(uc::errBAD_PARAM); return; }
    const bool more = !strcmp(val, "+");
    bool to_install = false;
    if (!strcmp(key, "file")) {
        p.row = 0;
        if (more && s.state() != fwup::CHECKING) { setError(uc::errBAD_PARAM); return; }
        if (!more) updateDrop();
        if (val[0]) {                                   // "" = DEL in the picker: none
            check_more(more ? s.step() : s.open(val), p);
            to_install = p.code == form::RES_DONE;
        }
    } else if (!strcmp(key, "latest") || !strcmp(key, "download")) {
        // The end of either is RES_DONE, a failure too: the Z80 then reads the
        // rows again, which are others now
        const bool load = key[0] == 'd';
        const bool checking = load && s.state() == fwup::CHECKING;
        const bool busy = checking || (fetch.busy() && load == (fetch.state() == fwup::Fetch::LOADING));
        if (more && !busy) { setError(uc::errBAD_PARAM); return; }
        bool ok = true;
        if (!more && busy) {                            // ESC
            fetch.cancel(true);
            if (checking) s.drop();
            strcpy(p.msg, "Stopped");
        } else if (checking) {
            ok = s.step();
            check_more(ok, p);
            // refused: it must not be there for the picker either
            if (!ok) { p.code = form::RES_DONE; f_unlink(fwup::Fetch::FILE_PATH); }
            to_install = ok && p.code == form::RES_DONE;
        } else {
            if (more) ok = fetch.step();
            else if (load) {
                if (!fwsig::have_keys()) { setError(uc::errBAD_PARAM); return; }
                fw_update_disarm();
                s.drop();                               // its memory is needed, and maybe its file replaced
                ok = fetch.load();
            } else ok = fetch.look();
            if (!ok) strcpy(p.msg, fetch.why());
            else if (fetch.busy()) fetch_more(p);
            else if (load) {
                ok = s.open(fwup::Fetch::FILE_PATH, fetch.latest());
                check_more(ok, p);
                if (!ok) p.code = form::RES_DONE;
            } else strcpy(p.msg, fetch.newer() ? "There is a newer version" : "Yours is up to date");
        }
        if (p.code == form::RES_DONE && !to_install) {
            updateState();
            p.row = updpage::row_of(!load && ok && fetch.newer() ? "download" : key);
        }
    } else if (!strcmp(key, "install")) {
        updateState();
        p.row = updpage::row_of(key);
        if (s.state() != fwup::READY) { setError(uc::errBAD_PARAM); return; }
        if (draftPages()) { p.code = form::RES_NO; strcpy(p.msg, "Save or discard first: Exit"); }
        else if (!fw_update_arm(s.job())) { p.code = form::RES_NO; strcpy(p.msg, "The SD card is not ready"); }
    } else { setError(uc::errBAD_PARAM); return; }
    if (to_install) { updateState(); p.row = updpage::row_of("install"); }     // the cursor goes there
    form::pack_result(p, buf_);
    setOutput(buf_, form::RESULT_SIZE, false);
}
