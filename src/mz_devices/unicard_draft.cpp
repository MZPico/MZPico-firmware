// Settings' unsaved changes (issue #57): the unicard device's ini writes go
// into a copy in memory from the moment Settings opens (FORM PAGES) until it
// is left (FORM DISCARD n=1) or the Z80 is reset. mzpico.ini is written by
// FORM SAVE only. Outside Settings no draft is open and every write goes to
// the file at once, as the explorer's "add to boot menu" does.
//
//   draft_open_  Settings runs
//   draft_       the edited text, kept only while it says something else than
//                the file (nullptr: read the file, nothing is unsaved)
//
// What a change does to the running card at once is taken back when the
// draft is dropped, each part from a record in RAM - a Z80 reset drops it in
// softReset(), where nothing may touch storage:
//   sound levels   levels_[], the level before the first change
//   time zone      clock_try_tz / clock_revert_tz (clock.cpp)
//   drives         the devices keep the saved configuration until SAVE;
//                  their own softReset() reverts to it, DISCARD goes through
//                  drives::discarded()
//   WiFi           cloud_wifi_remember / cloud_wifi_revert: core 0 reconnects
#include "unicard.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "ini_edit.hpp"
#include "ini_move.hpp"
#include "setup_page_drives.hpp"
#include <cstring>
#include <strings.h>

// -------------------- a change --------------------
// draftBegin(), one or more of draftKey / draftMove, draftEnd(result): all of
// them or none

// The new text in the place of the draft; the one draftBegin() found stays
// until draftEnd()
FRESULT UnicardDevice::draftPut(FRESULT r, char* text, size_t len) {
    if (r == FR_OK && len > ini_edit::MAX_FILE) { free(text); r = FR_DENIED; }   // it could not be read again
    if (r != FR_OK) return r;
    if (draft_ != draft_keep_) free(draft_);
    draft_ = text;
    return FR_OK;
}

FRESULT UnicardDevice::draftKey(const char* sec, const char* key, const char* fileval) {
    char* in = draft_;
    FRESULT r = in ? FR_OK : ini_edit::load(fil_, fno_, picoConfigPath.c_str(), &in, nullptr);
    if (r != FR_OK) return r;
    char* out = nullptr;
    size_t len = 0;
    r = ini_edit::set(in, sec, key, fileval, &out, &len);
    iniFree(in);
    return draftPut(r, out, len);
}

FRESULT UnicardDevice::draftMove(const char* sec, uint8_t op, const char* a, const char* b, const char* fileval) {
    char* in = draft_;
    FRESULT r = in ? FR_OK : ini_edit::load(fil_, fno_, picoConfigPath.c_str(), &in, nullptr);
    if (r != FR_OK) return r;
    char* out = nullptr;
    size_t len = 0;
    r = ini_move::text(in, strlen(in), sec, static_cast<ini_move::Op>(op), a, b, fileval, &out, &len);
    iniFree(in);
    return draftPut(r, out, len);
}

FRESULT UnicardDevice::draftEnd(FRESULT r) {
    if (!draft_open_) return r;
    char* drop = r == FR_OK ? draft_keep_ : draft_;
    if (r != FR_OK) draft_ = draft_keep_;
    if (drop != draft_) free(drop);
    draft_keep_ = nullptr;
    if (r == FR_OK) draftSettle();
    return r;
}

// The next line that says something: 1 a section, 2 a key, 0 = the end
static int next_setting(const char*& p, std::string& a, std::string& v) {
    while (*p) {
        const char* nl = strchr(p, '\n');
        const char* e = nl ? nl : p + strlen(p);
        const int t = form::ini_line(p, e, a, v);
        p = nl ? nl + 1 : e;
        if (t) return t;
    }
    return 0;
}

// The same sections, keys and values in the same order. Line ends, spacing,
// quotes and comments do not count: a changed line loses its trailing comment,
// and setting the value back must not leave "unsaved" behind
static bool same_settings(const char* x, const char* y) {
    static std::string xa, xv, ya, yv;                 // not on the core-1 stack
    for (;;) {
        const int t = next_setting(x, xa, xv);
        if (t != next_setting(y, ya, yv)) return false;
        if (!t) return true;
        if (strcasecmp(xa.c_str(), ya.c_str()) || (t == 2 && xv != yv)) return false;
    }
}

// A draft that says what the file says is no draft. If the file cannot be
// read now, the changes count as unsaved
void UnicardDevice::draftSettle() {
    char* f = nullptr;
    if (!draft_ || ini_edit::load(fil_, fno_, picoConfigPath.c_str(), &f, nullptr) != FR_OK) return;
    if (same_settings(draft_, f)) { free(draft_); draft_ = nullptr; }
    free(f);
}

// The level of a sound device before Settings changes it; false: no room
bool UnicardDevice::draftLevel(MZDevice* d, uint8_t ctrl) {
    if (!draft_open_) return true;
    for (uint8_t i = 0; i < levels_n_; i++) if (levels_[i].dev == d && levels_[i].ctrl == ctrl) return true;
    const int v = d->audioLevel(ctrl);
    if (v < 0) return true;                            // no such control: setAudioLevel says so
    if (levels_n_ == DRAFT_LEVELS) return false;
    levels_[levels_n_++] = {d, ctrl, static_cast<uint8_t>(v)};
    return true;
}

// -------------------- save and discard --------------------

// [menu] and [explorer] of a text into the copy GETCONFIG serves, as boot
// fills it (device.cpp): lower-case keys in the file's order, the last value
static void menus_from(const char* ini) {
    for (const char* name : { "menu", "explorer" }) {
        SectionConfig kv;
        std::string a, v;
        bool in = false;
        const char* p = ini;
        while (const int t = next_setting(p, a, v)) {
            if (t == 1) { in = !strcasecmp(a.c_str(), name); continue; }
            if (!in) continue;
            a = form::lower(a);
            size_t k = 0;
            while (k < kv.size() && kv[k].first != a) k++;
            if (k < kv.size()) kv[k].second = v; else kv.emplace_back(a, v);
        }
        auto it = picoConfig.begin();
        while (it != picoConfig.end() && it->first != name) ++it;
        if (it != picoConfig.end()) it->second.swap(kv);
        else if (!kv.empty()) picoConfig.emplace_back(name, std::move(kv));
    }
}

// The whole draft into the file, in one write. What was tried is the saved
// state from now on. A failure leaves everything as it was: the user can make
// room and save again
FRESULT UnicardDevice::draftSave() {
    if (!draft_) return FR_OK;
    const FRESULT r = ini_edit::store(fil_, picoConfigPath.c_str(), draft_, strlen(draft_));
    if (r != FR_OK) return r;
    menus_from(draft_);
    drives::saved(draft_);
    clock_keep_tz();
    draftWifiSaved(draft_);
    levels_n_ = 0;
    free(draft_);
    draft_ = nullptr;
    return FR_OK;
}

// reset: from softReset() - the drives revert themselves
void UnicardDevice::draftDrop(bool reset) {
    free(draft_);
    draft_ = nullptr;
    while (levels_n_) {
        const Level& l = levels_[--levels_n_];
        l.dev->setAudioLevel(l.ctrl, l.value);
    }
    clock_revert_tz();
    draftWifiRevert();
    if (reset) drives::forget(); else drives::discarded();
}

void UnicardDevice::cmdDraft() {
    const uint8_t op = buf_[0], n = buf_[1];
    const char* sec = reinterpret_cast<char*>(buf_ + 2);
    sec += strlen(sec) + 1;
    closeDir();
    if (!draft_open_) { setError(uc::errBAD_PARAM); return; }
    FRESULT r = FR_OK;
    if (op == form::OP_SAVE) {
        if (file_open_) { setError(uc::errBUSY); return; }   // fil_ is reused
        if (!sec[0]) r = draftSave();
        else if (!strcasecmp(sec, "cloud")) r = draftSaveWifi();
        else { setError(uc::errBAD_PARAM); return; }
    } else {
        draftDrop(false);
        if (n) draft_open_ = false;
    }
    ffDone(r);
    if (r == FR_OK) sts_note_ = draft_ != nullptr;
}
