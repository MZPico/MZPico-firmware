// Who may use the web interface: see web_auth.hpp
#include "web_auth.hpp"
#include "receive.hpp"          // rx_ms(), rx_random()
#include "wifi_secret.hpp"
#include "mbedtls/sha256.h"
#include <string.h>

namespace wa {
namespace {

char g_boot[wifi_secret::ENC_LEN + 1];      // the ini's value, until it is first needed
bool g_resolved = false;
bool g_set = false;
uint8_t g_rec[REC];

struct { uint8_t v[NONCE]; uint32_t ms; bool live; } g_nonce[2];
struct { uint8_t v[TOKEN]; uint32_t ms; bool live; } g_sess[2];
uint32_t g_fail_ms;
bool g_failed = false;

const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

void random_bytes(uint8_t* out, unsigned n) {
    for (unsigned i = 0; i < n; i += 4) {
        const uint32_t r = rx_random();
        for (unsigned k = 0; k < 4 && i + k < n; k++) out[i + k] = static_cast<uint8_t>(r >> (8 * k));
    }
}

// equal, in the same time whatever differs
bool same(const uint8_t* a, const uint8_t* b, unsigned n) {
    uint8_t d = 0;
    for (unsigned i = 0; i < n; i++) d |= static_cast<uint8_t>(a[i] ^ b[i]);
    return d == 0;
}

int b64_val(char c) {
    const char* p = c ? strchr(B64, c) : nullptr;
    return p ? static_cast<int>(p - B64) : -1;
}

// base64url of exactly REC bytes (40 -> 54 characters, no padding) and back
bool record_from(const char* t, uint8_t rec[REC]) {
    if (strlen(t) != REC_TEXT) return false;
    uint32_t acc = 0;
    unsigned bits = 0, o = 0;
    for (unsigned i = 0; i < REC_TEXT; i++) {
        const int v = b64_val(t[i]);
        if (v < 0) return false;
        acc = acc << 6 | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) { bits -= 8; if (o < REC) rec[o++] = static_cast<uint8_t>(acc >> bits); }
    }
    return o == REC;
}

void resolve() {
    if (g_resolved) return;
    g_resolved = true;
    char text[wifi_secret::PASS_MAX + 1];
    if (g_boot[0] && wifi_secret::decode(g_boot, text) == 0 && record_from(text, g_rec)) g_set = true;
    memset(g_boot, 0, sizeof(g_boot));
}

void new_session(uint8_t token[TOKEN]) {
    const uint32_t now = rx_ms();
    unsigned at = 0;
    // a free place, else the one idle longest
    if (g_sess[0].live && (!g_sess[1].live || now - g_sess[1].ms > now - g_sess[0].ms)) at = 1;
    random_bytes(g_sess[at].v, TOKEN);
    g_sess[at].ms = now;
    g_sess[at].live = true;
    memcpy(token, g_sess[at].v, TOKEN);
}

}  // namespace

void sha256(const uint8_t* a, size_t an, const uint8_t* b, size_t bn, uint8_t out[HASH]) {
    static mbedtls_sha256_context c;        // not on core 0's stack
    mbedtls_sha256_init(&c);
    mbedtls_sha256_starts(&c, 0);
    mbedtls_sha256_update(&c, a, an);
    if (bn) mbedtls_sha256_update(&c, b, bn);
    mbedtls_sha256_finish(&c, out);
    mbedtls_sha256_free(&c);
}

void boot(const char* enc) {
    g_boot[0] = 0;
    if (enc && strlen(enc) <= wifi_secret::ENC_LEN) strcpy(g_boot, enc);
    g_resolved = false;
    g_set = false;
}

bool is_set() {
    resolve();
    return g_set;
}

void hello(uint8_t salt[SALT], uint8_t nonce[NONCE]) {
    resolve();
    if (g_set) memcpy(salt, g_rec, SALT); else memset(salt, 0, SALT);
    const uint32_t now = rx_ms();
    // a place that is free or stale, else the older one
    unsigned at = 0;
    for (unsigned i = 0; i < 2; i++) if (g_nonce[i].live && now - g_nonce[i].ms > NONCE_MS) g_nonce[i].live = false;
    if (g_nonce[0].live && (!g_nonce[1].live || now - g_nonce[1].ms > now - g_nonce[0].ms)) at = 1;
    random_bytes(g_nonce[at].v, NONCE);
    g_nonce[at].ms = now;
    g_nonce[at].live = true;
    memcpy(nonce, g_nonce[at].v, NONCE);
}

Login login(const uint8_t proof[HASH], uint8_t token[TOKEN]) {
    resolve();
    const uint32_t now = rx_ms();
    if (g_failed && now - g_fail_ms < FAIL_MS) return L_WAIT;
    bool ok = false;
    if (g_set) {
        for (auto& n : g_nonce) {
            if (!n.live || now - n.ms > NONCE_MS) { n.live = false; continue; }
            uint8_t want[HASH];
            sha256(g_rec + SALT, HASH, n.v, NONCE, want);
            if (same(want, proof, HASH)) { ok = true; n.live = false; }     // one use
        }
    }
    if (!ok) { g_failed = true; g_fail_ms = now; return L_NO; }
    g_failed = false;
    new_session(token);
    return L_OK;
}

bool session(const uint8_t token[TOKEN]) {
    const uint32_t now = rx_ms();
    bool ok = false;
    for (auto& s : g_sess) {
        if (!s.live) continue;
        if (now - s.ms > IDLE_MS) { s.live = false; continue; }
        if (same(s.v, token, TOKEN)) { s.ms = now; ok = true; }
    }
    return ok;
}

void logout(const uint8_t token[TOKEN]) {
    for (auto& s : g_sess) if (s.live && same(s.v, token, TOKEN)) s.live = false;
}

void record_text(const uint8_t rec[REC], char out[REC_TEXT + 1]) {
    uint32_t acc = 0;
    unsigned bits = 0, o = 0;
    for (unsigned i = 0; i < REC; i++) {
        acc = acc << 8 | rec[i];
        bits += 8;
        while (bits >= 6) { bits -= 6; out[o++] = B64[(acc >> bits) & 63]; }
    }
    if (bits) out[o++] = B64[(acc << (6 - bits)) & 63];
    out[o] = 0;
}

void paired(const uint8_t rec[REC], uint8_t token[TOKEN]) {
    g_resolved = true;
    memcpy(g_rec, rec, REC);
    g_set = true;
    for (auto& s : g_sess) s.live = false;
    for (auto& n : g_nonce) n.live = false;
    g_failed = false;
    new_session(token);
}

}  // namespace wa
