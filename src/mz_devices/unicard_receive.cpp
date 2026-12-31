// The Setup page "Receive" (issue #66, setup_page_receive.hpp): what it shows,
// and the receiving, a piece per SET.
#include "unicard.hpp"
#include "device.hpp"
#include "config.hpp"
#include "file.hpp"
#include "cloud_fs.hpp"
#include "receive.hpp"
#include "setup_page_receive.hpp"
#include "setup_picker.hpp"
#include <stdio.h>
#include <string.h>
#include <strings.h>

static char folder[pick::PATH_LEN + 1];         // "" = the default

static bool volume(const char* path) {          // sd:/ or flash:/, there
    for (uint8_t i = 0; i < device_count; i++) {
        const size_t n = strlen(devices[i].name);
        if (!strncasecmp(path, devices[i].name, n) && !strncmp(path + n, ":/", 2)) return true;
    }
    return false;
}

void UnicardDevice::receiveState() {
    if (!folder[0] || !volume(folder)) strcpy(folder, volume("sd:/") ? "sd:/" : "flash:/");
    rxpage::now.folder = folder;
    cloud_wifi_ip(rxpage::now.ip);
}

// Is it the folder a drive shows as a disk? What the disk is made of must not
// change under it
static bool shown_as_disk(const char* path) {
    const auto same = [path](const std::string& s) {
        size_t a = strlen(path), b = s.size();
        while (a && path[a - 1] == '/') a--;
        while (b && s[b - 1] == '/') b--;
        return a == b && !strncasecmp(path, s.c_str(), a);
    };
    if (qd && qd->isDirMount() && same(qd->currentImage())) return true;
    for (uint8_t i = 0; fdc && i < 4; i++) if (fdc->driveStatus(i).dir && same(fdc->currentImage(i))) return true;
    return false;
}

void UnicardDevice::receiveSet(const char* key, const char* val, form::Plan& p) {
    if (!draft_open_) { setError(uc::errBAD_PARAM); return; }
    if (!strcmp(key, "into")) {
        p.row = rxpage::ROW_INTO;
        char to[pick::PATH_LEN + 1];
        snprintf(to, sizeof(to), "%s", val);
        size_t n = strlen(to), t = strlen(pick::THIS_DIR);
        if (n > t && !strcmp(to + n - t, pick::THIS_DIR)) to[n -= t] = 0;
        while (n > 1 && to[n - 1] == '/' && to[n - 2] != ':') to[--n] = 0;
        if (n && !volume(to)) { p.code = form::RES_NO; strcpy(p.msg, "On sd:/ or flash:/ only"); }
        else if (n && to[n - 1] != '/' && (f_stat(to, &fno_) != FR_OK || !(fno_.fattrib & AM_DIR))) { p.code = form::RES_NO; strcpy(p.msg, "There is no such folder"); }
        else strcpy(folder, to);                        // DEL: the default
    } else if (!strcmp(key, "start")) {
        p.row = rxpage::ROW_START;
        const bool more = !strcmp(val, "+");
        if (more ? !rx::running() : rx::running() && val[0]) { setError(uc::errBAD_PARAM); return; }
        bool ended = false;
        if (more) {
#ifdef MZPICO_WEB_JOBS
            // the Z80 asks again and again while this page waits: the web's
            // jobs get their slice here as in IDLE (a browser sets its
            // password with this page's code - that job runs now)
            webJobSlice(false);         // not Setup's forms: this is one of them, at work (unicard_web.cpp)
#endif
            rx::poll();
            ended = !rx::running();                     // by itself: text() says why
        } else if (rx::running()) {                     // ESC
            rx::stop(true);
            const unsigned n = rx::received();
            snprintf(p.msg, sizeof(p.msg), "%u file%s received", n, n == 1 ? "" : "s");
        } else {
            updateDrop();                               // its memory is needed, and its file may be replaced
            if (!rxpage::now.ip[0]) { p.code = form::RES_NO; strcpy(p.msg, "WiFi is not connected"); }
            else if (!rx::start(folder, draftPages() ? draftPath() : "", shown_as_disk(folder))) { p.code = form::RES_NO; strcpy(p.msg, rx::why()); }
        }
        if (rx::running()) p.code = form::RES_MORE;
        if (rx::running() || ended) rx::text(p.msg);
    } else { setError(uc::errBAD_PARAM); return; }
    form::pack_result(p, buf_);
    setOutput(buf_, form::RESULT_SIZE, false);
}
