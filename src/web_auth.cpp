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

constexpr unsigned USED = 16, FAILS = 4, KNOWN = 2, BUDGET = 5;
constexpr uint32_t BUDGET_MS = 2000;        // one more wrong login allowed every so long
// A nonce is not kept: it is the time it was made and a MAC of that and the
// asker's address under a key that never leaves the card - nobody's hellos
// can use up or push out anybody else's. Kept are only the ones a login used.
uint8_t g_key[HASH];
struct { uint8_t v[NONCE]; uint32_t ms; bool live; } g_used[USED];
struct { uint8_t v[TOKEN]; uint32_t ms, born, peer; bool live; } g_sess[2];
struct { uint32_t peer, ms; bool live; } g_fail[FAILS];     // who failed last, and when
struct { uint32_t peer; bool live; } g_known[KNOWN];        // who logged in last (since power-on)
unsigned g_budget = BUDGET, g_known_at = 0;                 // wrong logins the card still takes from strangers
uint32_t g_budget_ms = 0;
uint8_t g_pool[HASH];           // never given out: what the random bytes are derived from
uint32_t g_drawn = 0;
bool g_pool_set = false;

const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

void raw_random(uint8_t* out, unsigned n) {
    for (unsigned i = 0; i < n; i += 4) {
        const uint32_t r = rx_random();
        for (unsigned k = 0; k < 4 && i + k < n; k++) out[i + k] = static_cast<uint8_t>(r >> (8 * k));
    }
}

}  // namespace
void sha256(const uint8_t* a, size_t an, const uint8_t* b, size_t bn, uint8_t out[HASH]);
namespace {

// Up to 32 random bytes. Nonces go to whoever asks, and the generator behind
// rx_random() is no cryptographic one: what is given out is a hash of a pool
// that never leaves the card, a counter and fresh words - not the words.
void random_bytes(uint8_t* out, unsigned n) {
    if (!g_pool_set) { raw_random(g_pool, HASH); g_pool_set = true; }
    uint8_t in[4 + 16], h[HASH];
    g_drawn++;
    memcpy(in, &g_drawn, 4);
    raw_random(in + 4, 16);
    sha256(g_pool, HASH, in, sizeof(in), h);
    memcpy(out, h, n < HASH ? n : HASH);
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

void new_session(uint32_t peer, uint8_t token[TOKEN]) {
    const uint32_t now = rx_ms();
    unsigned at = 0;
    // a free place, else the one idle longest
    if (g_sess[0].live && (!g_sess[1].live || now - g_sess[1].ms > now - g_sess[0].ms)) at = 1;
    random_bytes(g_sess[at].v, TOKEN);
    g_sess[at].ms = g_sess[at].born = now;
    g_sess[at].peer = peer;
    g_sess[at].live = true;
    memcpy(token, g_sess[at].v, TOKEN);
    for (auto& k : g_known) if (k.live && k.peer == peer) return;
    g_known[g_known_at].peer = peer;
    g_known[g_known_at].live = true;
    g_known_at = (g_known_at + 1) % KNOWN;
}

// ms (4) || a running number (2) || MAC (10) of the address and both
bool g_keyed = false;
void make_nonce(uint32_t peer, uint32_t ms, uint16_t nr, uint8_t nonce[NONCE]) {
    if (!g_keyed) { random_bytes(g_key, HASH); g_keyed = true; }
    uint8_t in[10], h[HASH];
    memcpy(in, &peer, 4);
    memcpy(in + 4, &ms, 4);
    memcpy(in + 8, &nr, 2);
    sha256(g_key, HASH, in, sizeof(in), h);
    memcpy(nonce, &ms, 4);
    memcpy(nonce + 4, &nr, 2);
    memcpy(nonce + 6, h, NONCE - 6);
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

void hello(uint32_t peer, uint8_t salt[SALT], uint8_t nonce[NONCE]) {
    resolve();
    if (g_set) memcpy(salt, g_rec, SALT); else memset(salt, 0, SALT);
    static uint16_t nr;
    make_nonce(peer, rx_ms(), ++nr, nonce);
}

Login login(uint32_t peer, const uint8_t nonce[NONCE], const uint8_t proof[HASH], uint8_t token[TOKEN]) {
    resolve();
    const uint32_t now = rx_ms();
    for (auto& f : g_fail) if (f.live && f.peer == peer && now - f.ms < FAIL_MS) return L_WAIT;
    // Wrong logins of everybody together: a few at once, then one every two
    // seconds - a wait per address alone ends with the number of addresses.
    // Who logged in before (since power-on) is not held up by the others.
    while (g_budget < BUDGET && now - g_budget_ms >= BUDGET_MS) { g_budget++; g_budget_ms += BUDGET_MS; }
    bool known = false;
    for (auto& k : g_known) if (k.live && k.peer == peer) known = true;
    if (!known && !g_budget) return L_WAIT;
    bool ok = false;
    uint32_t ms;
    uint16_t nr;
    memcpy(&ms, nonce, 4);
    memcpy(&nr, nonce + 4, 2);
    uint8_t want[HASH];
    make_nonce(peer, ms, nr, want);
    if (g_set && now - ms <= NONCE_MS && same(want, nonce, NONCE)) {
        bool used = false;
        for (auto& u : g_used) if (u.live && same(u.v, nonce, NONCE)) used = true;
        sha256(g_rec + SALT, HASH, nonce, NONCE, want);
        if (!used && same(want, proof, HASH)) {
            // one use: remembered while it could come again. No place for
            // that (four logins in a minute already): not now
            int at = -1;
            for (unsigned i = 0; i < USED && at < 0; i++) if (!g_used[i].live || now - g_used[i].ms > NONCE_MS) at = static_cast<int>(i);
            if (at < 0) return L_WAIT;
            ok = true;
            memcpy(g_used[at].v, nonce, NONCE);
            g_used[at].ms = ms;
            g_used[at].live = true;
        }
    }
    if (!ok) {
        if (g_budget == BUDGET) g_budget_ms = now;
        if (g_budget) g_budget--;
        // remembered for this peer: its own place, else a free one, else the oldest
        unsigned at = 0;
        bool found = false;
        for (unsigned i = 0; i < FAILS && !found; i++) if (g_fail[i].live && g_fail[i].peer == peer) { at = i; found = true; }
        for (unsigned i = 0; i < FAILS && !found; i++) if (!g_fail[i].live || now - g_fail[i].ms >= FAIL_MS) { at = i; found = true; }
        for (unsigned i = 1; i < FAILS && !found; i++) if (now - g_fail[i].ms > now - g_fail[at].ms) at = i;
        g_fail[at].peer = peer;
        g_fail[at].ms = now;
        g_fail[at].live = true;
        return L_NO;
    }
    new_session(peer, token);
    return L_OK;
}

bool session(uint32_t peer, const uint8_t token[TOKEN]) {
    const uint32_t now = rx_ms();
    bool ok = false;
    for (auto& s : g_sess) {
        if (!s.live) continue;
        if (now - s.ms > IDLE_MS || now - s.born > LIFE_MS) { s.live = false; continue; }
        if (s.peer == peer && same(s.v, token, TOKEN)) { s.ms = now; ok = true; }
    }
    return ok;
}

// Now and then (rest_api.cpp, every second): what is over is ended here and
// not only when it is asked for - the clock is 32 bits of milliseconds, and
// after 49.7 days a time long past looks new again. Nonces of before that
// turn end with their key.
void tick() {
    static uint32_t last;
    const uint32_t now = rx_ms();
    if (now < last) g_keyed = false;
    last = now;
    for (auto& s : g_sess) if (s.live && (now - s.ms > IDLE_MS || now - s.born > LIFE_MS)) s.live = false;
    for (auto& u : g_used) if (u.live && now - u.ms > NONCE_MS) u.live = false;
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

bool stored(const char* text) {
    uint8_t rec[REC];
    if (!record_from(text, rec)) return false;
    g_resolved = true;
    memset(g_boot, 0, sizeof(g_boot));
    memcpy(g_rec, rec, REC);
    g_set = true;
    for (auto& s : g_sess) s.live = false;
    for (auto& k : g_known) k.live = false;
    return true;
}

void open_session(uint32_t peer, uint8_t token[TOKEN]) {
    new_session(peer, token);
}

}  // namespace wa
