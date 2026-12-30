// Settings' unsaved changes (issue #57): the unicard device's ini writes go
// into a copy in memory from the moment Settings opens (FORM PAGES) until it
// is left (FORM DISCARD n=1) or the Z80 is reset. mzpico.ini is written by
// FORM SAVE only. Outside Settings no draft is open and every write goes to
// the file at once, as the explorer's "add to boot menu" does.
//
//   draft_open_  Settings runs
//   draft_       the edited text, kept only while it says something else than
//                the file (nullptr: read the file, nothing is unsaved)
//   place_       the volume the next Save writes to, if not the one in use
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
#include "wifi_secret.hpp"
#include "config.hpp"
#include "ini_edit.hpp"
#include "ini_move.hpp"
#include "setup_page_drives.hpp"
#include "setup_page_config.hpp"
#include "default_ini.h"
#include "file.hpp"
#include "ff_full.hpp"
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

// Which pages the draft changes. One that changes nothing is no draft: the
// text goes, and with it what an edit did to a line's spacing and comment. If
// the file cannot be read now, what was unsaved stays so
void UnicardDevice::draftSettle() {
    if (!draft_) { draft_pages_ = 0; return; }
    char* f = nullptr;
    const bool read = ini_edit::load(fil_, fno_, picoConfigPath.c_str(), &f, nullptr) == FR_OK;
    if (read || !draft_pages_) draft_pages_ = form::changed_pages(draft_, f);
    free(f);
    if (!draft_pages_) { free(draft_); draft_ = nullptr; loaded_ = false; }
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

static const char* path_on(uint8_t place) { return place == cfgpage::SD ? "sd:/mzpico.ini" : "flash:/mzpico.ini"; }

const char* UnicardDevice::draftPath() const { return place_ ? path_on(place_) : picoConfigPath.c_str(); }

uint16_t UnicardDevice::draftPages() const {
    if (!place_) return draft_pages_;
    const int i = form::page_index(form::K_FORM, cfgpage::PAGE);
    return static_cast<uint16_t>(draft_pages_ | (i < 0 ? 0 : 1u << i));
}

// The whole draft into the file, in one write; the file before it is kept as
// mzpico.bak (ini_edit.hpp). What was tried is the saved state from now on. A
// failure leaves the draft as it was, and the file in use: the user can make
// room and save again
FRESULT UnicardDevice::draftSave() {
    if (!draft_ && !place_) return FR_OK;
    char* text = draft_;
    FRESULT r = text ? FR_OK : ini_edit::load(fil_, fno_, picoConfigPath.c_str(), &text, nullptr);
    if (r != FR_OK) return r;
    const char* const path = draftPath();
    // an earlier attempt to move may have got as far as the new file: writing
    // it once more would make it its own backup
    char* there = nullptr;
    const bool done = place_ && ini_edit::load(fil_, fno_, path, &there, nullptr) == FR_OK && !strcmp(there, text);
    free(there);
    if (!done) r = ini_edit::store(fil_, fno_, path, text, strlen(text), true);
    // away from sd:/: the card reads that one first as long as it is there
    if (r == FR_OK && place_ == cfgpage::FLASH && ini_edit::retire(fno_, picoConfigPath.c_str()) != FR_OK)
        r = static_cast<FRESULT>(FF_SD_INI_STAYS);
    if (r != FR_OK) { iniFree(text); return r; }
    if (place_) picoConfigPath = path;
    place_ = 0;
    // loaded settings wait for the restart: the drives keep what they have,
    // and what a Z80 reset gives them
    if (loaded_) restart_due_ = true;
    menus_from(text);
    drives::saved(text, restart_due_);
    clock_keep_tz();
    draftWifiSaved(text);
    levels_n_ = 0;
    iniFree(text);
    free(draft_);
    draft_ = nullptr;
    draft_pages_ = 0;
    loaded_ = false;
    return FR_OK;
}

// -------------------- the Config page --------------------

void UnicardDevice::configState() {
    cfgpage::State& s = cfgpage::now;
    s.used = !strncasecmp(picoConfigPath.c_str(), "sd:", 3) ? cfgpage::SD : cfgpage::FLASH;
    s.target = place_ ? place_ : s.used;
    // the other volume: mounted at boot (a card that never was there is not
    // asked: that takes the driver's timeout), and it answers "no such file"
    const char* const other = path_on(s.used == cfgpage::SD ? cfgpage::FLASH : cfgpage::SD);
    s.other_there = false;
    for (uint8_t i = 0; i < device_count; i++) {
        const size_t n = strlen(devices[i].name);
        if (strncasecmp(devices[i].name, other, n) || other[n] != ':') continue;
        const FRESULT r = f_stat(other, &fno_);
        s.other_there = r == FR_OK || r == FR_NO_FILE;
    }
    char bak[ini_edit::PATH_MAX_LEN];
    ini_edit::bak_path(picoConfigPath.c_str(), bak);
    s.previous = f_stat(bak, &fno_) == FR_OK;
    s.changes = draft_ != nullptr;
}

// mzpico.bak, or the built-in settings with the WiFi network of the current
// ones, as the draft. Nothing in the running card changes; what other pages
// changed at once can still be taken back
FRESULT UnicardDevice::draftLoad(bool previous) {
    char* text = nullptr;
    size_t len = 0;
    FRESULT r;
    draftBegin();
    if (previous) {
        char bak[ini_edit::PATH_MAX_LEN];
        ini_edit::bak_path(picoConfigPath.c_str(), bak);
        r = ini_edit::load(fil_, fno_, bak, &text, &len);
        r = draftPut(r, text, len);
    } else {
        len = strlen(mzpico_default_ini);
        text = static_cast<char*>(malloc(len + 1));
        if (text) memcpy(text, mzpico_default_ini, len + 1);
        // the current ones: the draft, which stays until draftEnd (draft_keep_), or the file
        char* cur = draft_;
        r = text ? FR_OK : FR_NOT_ENOUGH_CORE;
        if (r == FR_OK && !cur) {
            r = ini_edit::load(fil_, fno_, picoConfigPath.c_str(), &cur, nullptr);
            if (r == FR_NO_FILE) r = FR_OK;
        }
        char* const own = cur == draft_ ? nullptr : cur;
        if (r != FR_OK) free(text); else r = draftPut(r, text, len);
        for (const char* key : { "wifi_ssid", wifi_secret::KEY_ENC, wifi_secret::KEY_PLAIN }) {
            std::string v;
            if (r != FR_OK || !cur || !form::ini_value(cur, "cloud", key, v) || v.empty()) continue;
            char* q = static_cast<char*>(malloc(2 * v.size() + 3));
            if (q) iniQuote(q, v.c_str());
            r = q ? draftKey("cloud", key, q) : FR_NOT_ENOUGH_CORE;
            free(q);
        }
        free(own);
    }
    if (r == FR_OK) draftScramble();
    r = draftEnd(r);
    if (r == FR_OK) loaded_ = draft_ != nullptr;
    return r;
}

void UnicardDevice::draftConfig(const char* key, form::Plan& p) {
    cfgpage::State& s = cfgpage::now;                      // configState() was just here
    if (!draft_open_) { setError(uc::errBAD_PARAM); return; }
    if (file_open_) { setError(uc::errBUSY); return; }
    if (!strcmp(key, "place")) {
        p.row = 0;
        if (place_) {
            place_ = 0;
            snprintf(p.msg, sizeof(p.msg), "They stay on %s", cfgpage::place_name(s.used));
        } else if (!s.other_there) {
            p.code = 1;
            strcpy(p.msg, s.used == cfgpage::SD ? "flash:/ cannot be used" : "No SD card");
        } else {
            place_ = s.used == cfgpage::SD ? cfgpage::FLASH : cfgpage::SD;
            snprintf(p.msg, sizeof(p.msg), "Set: Save writes to %s", cfgpage::place_name(place_));
        }
    } else if (!strcmp(key, "previous") || !strcmp(key, "default")) {
        const bool previous = key[0] == 'p';
        p.row = previous ? 1 : 2;
        const FRESULT r = draftLoad(previous);
        if (r != FR_OK) { ffDone(r); return; }
        strcpy(p.msg, draft_ ? "Loaded: save+restart on Exit" : "The same as saved already");
    } else { setError(uc::errBAD_PARAM); return; }
    form::pack_result(p, buf_);
    setOutput(buf_, form::RESULT_SIZE, false);
}

// reset: from softReset() - the drives revert themselves
void UnicardDevice::draftDrop(bool reset) {
    free(draft_);
    draft_ = nullptr;
    draft_pages_ = 0;
    place_ = 0;
    loaded_ = false;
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
    closeDir();
    if (!draft_open_) { setError(uc::errBAD_PARAM); return; }
    FRESULT r = FR_OK;
    if (op == form::OP_SAVE) {
        if (file_open_) { setError(uc::errBUSY); return; }   // fil_ is reused
        r = draftSave();
    } else {
        draftDrop(false);
        if (n) { draft_open_ = false; draft_owner_ = DraftOwner::NONE; updateDrop(); }
    }
    ffDone(r);
    if (r == FR_OK) sts_note_ = draftPages();
}
