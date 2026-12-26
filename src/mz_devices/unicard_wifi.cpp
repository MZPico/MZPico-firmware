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
// not read a file.
void UnicardDevice::draftWifiSet(const char* ssid, const char* pass) {
    if (!wifi_tried_) {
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
    sts_note_ = draft_ != nullptr;
}

// SAVE of the WiFi page: the draft's network and password into the file as
// it is; the other changes stay unsaved
FRESULT UnicardDevice::draftSaveWifi() {
    if (!draft_) return FR_OK;
    char* text = nullptr;
    size_t len = 0;
    FRESULT r = ini_edit::load(fil_, fno_, picoConfigPath.c_str(), &text, &len);
    static const char* const keys[3] = { "wifi_ssid", wifi_secret::KEY_ENC, wifi_secret::KEY_PLAIN };
    for (int i = 0; i < 3 && r == FR_OK; i++) {
        std::string v;
        form::ini_value(draft_, "cloud", keys[i], v);
        char* q = static_cast<char*>(malloc(2 * v.size() + 3));
        char* out = nullptr;
        if (q) iniQuote(q, v.c_str());
        r = q ? ini_edit::set(text, "cloud", keys[i], q, &out, &len) : FR_NOT_ENOUGH_CORE;
        free(q);
        if (r == FR_OK) { free(text); text = out; }
    }
    if (r == FR_OK) r = len > ini_edit::MAX_FILE ? FR_DENIED : ini_edit::store(fil_, picoConfigPath.c_str(), text, len);
    if (r == FR_OK) draftWifiSaved(text);
    free(text);
    if (r == FR_OK) draftSettle();
    return r;
}

// `ini` is the file now: the network in use is no longer a try, and a
// password typed in Options may have replaced an unreadable one
void UnicardDevice::draftWifiSaved(const char* ini) {
    wifi_tried_ = false;
    if (!wifi_secret::unreadable()) return;
    if (wifi_of(ini, g_ssid, g_pass)) wifi_secret::set_unreadable(false);
    memset(g_pass, 0, sizeof(g_pass));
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
FRESULT UnicardDevice::draftSaveWifi() { return FR_INVALID_PARAMETER; }
void UnicardDevice::draftWifiSaved(const char*) {}
void UnicardDevice::draftWifiRevert() {}
#endif
