// The unicard device and the scrambled WiFi password (src/wifi_secret.hpp):
// how [cloud] wifi_password is stored, and the conversion of a plain one
// when Settings is opened. Core 1, under EXWAIT, as every ini rewrite.
#include "unicard.hpp"
#include "wifi_secret.hpp"
#ifdef MZPICO_WIFI_SECRET
#include "config.hpp"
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
    if (r == FR_OK) wifi_secret::set_unreadable(false);
    return r;
}

// Settings was opened (FORM PAGES): a plain password in the loaded ini is
// replaced by the scrambled one. Nothing to do costs a look at the config
// in memory; else the file decides (the Config page may have replaced it
// since boot) and is rewritten. A failure (write-protected card...) is
// silent: the plain line stays and works, the next opening tries again.
void UnicardDevice::convertWifiPassword() {
    bool plain = false;
    for (const auto& s : picoConfig) {
        if (strcasecmp(s.first.c_str(), "cloud")) continue;
        for (const auto& kv : s.second)
            if (!strcasecmp(kv.first.c_str(), wifi_secret::KEY_PLAIN) && !kv.second.empty()) plain = true;
    }
    if (!plain) return;
    char* in = iniText();
    if (!in) return;
    std::string a, v, pass;
    bool in_cloud = false;
    for (const char* p = in; *p; ) {
        const char* nl = strchr(p, '\n');
        const char* e = nl ? nl : p + strlen(p);
        const int t = form::ini_line(p, e, a, v);
        if (t == 1) in_cloud = !strcasecmp(a.c_str(), "cloud");
        else if (t == 2 && in_cloud && !strcasecmp(a.c_str(), wifi_secret::KEY_PLAIN)) pass = v;   // the last definition, as iniparser
        if (!nl) break;
        p = nl + 1;
    }
    free(in);
    if (pass.empty() || pass.size() > wifi_secret::PASS_MAX) return;
    storeWifiPassword(pass.c_str());
}
#endif
