// The unicard device and the scrambled WiFi password (src/wifi_secret.hpp):
// how [cloud] wifi_password is stored, and the conversion of a plain one
// when Settings is opened. Core 1, under EXWAIT, as every ini rewrite.
#include "unicard.hpp"
#include "wifi_secret.hpp"
#ifdef MZPICO_WIFI_SECRET
#include "config.hpp"
#include "ini_edit.hpp"
#include <cstring>
#include <strings.h>

// The password into the loaded ini: scrambled as wifi_password_enc, and the
// plain wifi_password line removed. The scrambled line is written first: a
// rewrite cut in between leaves both keys with the same password (the plain
// one wins at boot). An empty password (open network) removes both keys.
FRESULT UnicardDevice::storeWifiPassword(const char* pass) {
    FRESULT r = FR_OK;
    if (*pass) {
        static char enc[wifi_secret::ENC_LEN + 1];      // not on the core-1 stack
        if (!wifi_secret::encode(pass, enc)) return FR_INVALID_PARAMETER;
        r = setConfigKey("cloud", wifi_secret::KEY_ENC, enc, enc);   // base64url: nothing to quote
    } else {
        r = setConfigKey("cloud", wifi_secret::KEY_ENC, "", "");
    }
    if (r == FR_OK) r = setConfigKey("cloud", wifi_secret::KEY_PLAIN, "", "");
    // what the file holds now is readable by this card (or nothing)
    // (a draft: once it is saved, draftWifiSaved)
    if (r == FR_OK && !draft_open_) wifi_secret::set_unreadable(false);
    return r;
}

// Settings was opened (FORM PAGES): a plain password in the loaded ini is
// replaced by the scrambled one. The file decides: boot keeps only [menu]
// and [explorer] in memory (device.cpp), and the Config page may have
// replaced the file since. That is one read of the ini, as every page of
// Settings makes; without a plain password nothing is written. A failure
// (write-protected card...) is silent: the plain line stays and works, the
// next opening tries again.
void UnicardDevice::convertWifiPassword() {
    char* in = iniText();
    if (!in) return;
    std::string pass;
    form::ini_value(in, "cloud", wifi_secret::KEY_PLAIN, pass);
    free(in);
    if (pass.empty() || pass.size() > wifi_secret::PASS_MAX) return;
    storeWifiPassword(pass.c_str());
}

// -------------------- the draft (unicard_draft.cpp) --------------------

// The network an ini gives, as boot reads it (a plain password wins); false:
// it has a password this card cannot read. ssid[CLOUD_SSID_MAX + 1],
// pass[PASS_MAX + 1]
static bool wifi_of(const char* ini, char* ssid, char* pass) {
    std::string v;
    ssid[0] = pass[0] = 0;
    if (form::ini_value(ini, "cloud", "wifi_ssid", v)) { strncpy(ssid, v.c_str(), CLOUD_SSID_MAX); ssid[CLOUD_SSID_MAX] = 0; }
    if (form::ini_value(ini, "cloud", wifi_secret::KEY_PLAIN, v) && !v.empty()) {
        strncpy(pass, v.c_str(), wifi_secret::PASS_MAX);
        pass[wifi_secret::PASS_MAX] = 0;
        return true;
    }
    return !form::ini_value(ini, "cloud", wifi_secret::KEY_ENC, v) || v.empty() || wifi_secret::decode(v.c_str(), pass) == 0;
}

// static: not on the core-1 stack
static char g_ssid[CLOUD_SSID_MAX + 1];
static char g_pass[wifi_secret::PASS_MAX + 1];

// WIFISET with a draft open: the change goes into the draft - refused as a
// whole when it cannot - and the card joins the network at once. The saved
// network is remembered first, in RAM: a Z80 reset goes back to it and must
// not read a file. While saved settings wait for the restart (restart_due_)
// the file names a network the card is not on: then it is the one in use.
void UnicardDevice::draftWifiSet(const char* ssid, const char* pass) {
    if (!wifi_tried_ && restart_due_) {
        wifi_old_unreadable_ = wifi_secret::unreadable();
        if (!cloud_wifi_remember(nullptr, nullptr)) { setError(uc::errBUSY); return; }
    } else if (!wifi_tried_) {
        char* f = nullptr;
        const FRESULT r = ini_edit::load(fil_, fno_, picoConfigPath.c_str(), &f, nullptr);
        if (r != FR_OK) { ffDone(r); return; }
        wifi_old_unreadable_ = !wifi_of(f, g_ssid, g_pass);
        free(f);
        const bool ok = cloud_wifi_remember(g_ssid, g_pass);
        memset(g_pass, 0, sizeof(g_pass));
        if (!ok) { setError(uc::errBUSY); return; }
    }
    draftBegin();
    char* q = static_cast<char*>(malloc(2 * CLOUD_SSID_MAX + 3));
    FRESULT r = q ? FR_OK : FR_NOT_ENOUGH_CORE;
    if (q) { iniQuote(q, ssid); r = setConfigKey("cloud", "wifi_ssid", ssid, q); free(q); }
    if (r == FR_OK) r = storeWifiPassword(pass);
    if (r != FR_OK) { ffDone(draftEnd(r)); return; }
    // both before core 0 sees the change, as in cmdWifiSet
    const bool unreadable = wifi_secret::unreadable();
    wifi_secret::cancel_boot();
    wifi_secret::set_unreadable(false);
    if (!cloud_wifi_change(ssid, pass)) {              // the change before it is still being taken over
        wifi_secret::set_unreadable(unreadable);
        draftEnd(FR_LOCKED);
        setError(uc::errBUSY);
        return;
    }
    wifi_tried_ = true;
    ffDone(draftEnd(FR_OK));
    // the network that waits for the restart was joined by hand: the file has
    // it, there is nothing to drop
    if (restart_due_ && !draft_) wifi_tried_ = false;
    sts_note_ = draftPages();
}

// `ini` is the file now: the network in use is no longer a try, and a
// password typed in All settings may have replaced an unreadable one - which
// the card goes on having if the file waits for the restart
void UnicardDevice::draftWifiSaved(const char* ini) {
    wifi_tried_ = false;
    if (restart_due_ || !wifi_secret::unreadable()) return;
    if (wifi_of(ini, g_ssid, g_pass)) wifi_secret::set_unreadable(false);
    memset(g_pass, 0, sizeof(g_pass));
}

// Whole settings were loaded into the draft (Config page): a plain password in
// them is scrambled, as in a file when Setup is opened. The value that
// mzpico.ini has for the same password is used again: the same password is no
// change
void UnicardDevice::draftScramble() {
    std::string v;
    if (!draft_ || !form::ini_value(draft_, "cloud", wifi_secret::KEY_PLAIN, v) || v.empty() || v.size() > wifi_secret::PASS_MAX) return;
    char* f = nullptr;
    std::string enc;
    if (ini_edit::load(fil_, fno_, picoConfigPath.c_str(), &f, nullptr) == FR_OK && form::ini_value(f, "cloud", wifi_secret::KEY_ENC, enc) &&
        wifi_secret::decode(enc.c_str(), g_pass) == 0 && v == g_pass) {
        if (setConfigKey("cloud", wifi_secret::KEY_ENC, enc.c_str(), enc.c_str()) == FR_OK) setConfigKey("cloud", wifi_secret::KEY_PLAIN, "", "");
    } else storeWifiPassword(v.c_str());               // a failure leaves the plain line, which works
    memset(g_pass, 0, sizeof(g_pass));
    free(f);
}

// Back to the saved network, if another one was tried (core 0 does it)
void UnicardDevice::draftWifiRevert() {
    if (!wifi_tried_) return;
    wifi_tried_ = false;
    wifi_secret::cancel_boot();
    wifi_secret::set_unreadable(wifi_old_unreadable_);
    cloud_wifi_revert();
}
#else
// No WiFi on this board
void UnicardDevice::draftWifiSet(const char*, const char*) {}
void UnicardDevice::draftWifiSaved(const char*) {}
void UnicardDevice::draftWifiRevert() {}
void UnicardDevice::draftScramble() {}
#endif
