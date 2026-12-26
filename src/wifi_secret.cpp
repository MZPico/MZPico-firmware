// The WiFi password in mzpico.ini, scrambled: see wifi_secret.hpp.
// BLAKE2s (RFC 7693) and ChaCha20 (RFC 8439), written for size: this is
// called a few times per session, never on the bus path. The core stacks are
// ~2 KB: buffers live in a per-core work area, the primitives keep ~130
// bytes of locals.
#include "wifi_secret.hpp"
#ifdef MZPICO_WIFI_SECRET
#include <string.h>

#ifdef WIFI_SECRET_SIM
#include <stdio.h>
#else
#include "pico/unique_id.h"
#include "pico/rand.h"
#include "pico/platform.h"
#endif

namespace wifi_secret {

// -------------------- platform --------------------

#ifdef WIFI_SECRET_SIM
uint8_t sim_board_id[8] = {0xE6, 0x60, 0x58, 0x38, 0x83, 0x12, 0x34, 0x56};
void (*sim_random)(uint8_t* out, unsigned n) = nullptr;
static void board_id(uint8_t id[8]) { memcpy(id, sim_board_id, 8); }
static void random16(uint8_t* out) {
    if (sim_random) { sim_random(out, 16); return; }
    FILE* f = fopen("/dev/urandom", "rb");
    if (f) { if (fread(out, 1, 16, f) != 16) memset(out, 0, 16); fclose(f); }
}
static unsigned core() { return 0; }
#else
static void board_id(uint8_t id[8]) {
    pico_unique_board_id_t b;
    pico_get_unique_board_id(&b);
    memcpy(id, b.id, 8);
}
// pico_rand: a xoroshiro128** state seeded from the ring oscillator's random
// bit, the power-up RAM contents, the board ID and the time, with ROSC bits
// and the timer mixed in again at every call (the RP2040 has no TRNG). The
// nonce is also made to depend on the password (wifi_secret.hpp), so a weak
// draw cannot make two different passwords share a keystream.
static void random16(uint8_t* out) {
    rng_128_t r;
    get_rand_128(&r);
    memcpy(out, &r, 16);
}
static unsigned core() { return get_core_num(); }
#endif

// -------------------- BLAKE2s, ChaCha20 --------------------

namespace {

const uint32_t IV[8] = {
    0x6A09E667, 0xBB67AE85, 0x3C6EF372, 0xA54FF53A, 0x510E527F, 0x9B05688C, 0x1F83D9AB, 0x5BE0CD19
};
const uint8_t SIGMA[10][16] = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 },
    { 14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3 },
    { 11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4 },
    { 7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8 },
    { 9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13 },
    { 2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9 },
    { 12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11 },
    { 13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10 },
    { 6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5 },
    { 10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0 },
};
// The four columns, then the four diagonals, of a 4x4 word state: the
// order of both BLAKE2s's G and ChaCha's quarter round
const uint8_t QUAD[8][4] = {
    { 0, 4, 8, 12 }, { 1, 5, 9, 13 }, { 2, 6, 10, 14 }, { 3, 7, 11, 15 },
    { 0, 5, 10, 15 }, { 1, 6, 11, 12 }, { 2, 7, 8, 13 }, { 3, 4, 9, 14 },
};

inline uint32_t rotr(uint32_t x, unsigned r) { return (x >> r) | (x << (32 - r)); }
inline uint32_t rotl(uint32_t x, unsigned r) { return (x << r) | (x >> (32 - r)); }
inline uint32_t le32(const uint8_t* p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

struct B2 {
    uint32_t h[8];
    uint32_t t;             // bytes compressed so far (messages here are tiny)
    uint8_t buf[64];
    uint8_t n;
};

// The per-core work area: nothing here is bigger than a few words on the stack
struct Work {
    B2 b2;
    uint8_t key[32];
    uint8_t raw[92];        // N[12] C[64] T[16]
    uint8_t plain[64];
    uint8_t rnd[16];
    uint8_t tag[16];
    uint8_t id[8];
};
Work g_work[2];

void b2_compress(B2& s, bool last) {
    uint32_t v[16], m[16];
    for (unsigned i = 0; i < 16; i++) m[i] = le32(s.buf + 4 * i);
    for (unsigned i = 0; i < 8; i++) { v[i] = s.h[i]; v[i + 8] = IV[i]; }
    v[12] ^= s.t;
    if (last) v[14] = ~v[14];
    for (unsigned r = 0; r < 10; r++)
        for (unsigned g = 0; g < 8; g++) {
            const uint8_t* q = QUAD[g];
            uint32_t &a = v[q[0]], &b = v[q[1]], &c = v[q[2]], &d = v[q[3]];
            a += b + m[SIGMA[r][2 * g]];     d = rotr(d ^ a, 16); c += d; b = rotr(b ^ c, 12);
            a += b + m[SIGMA[r][2 * g + 1]]; d = rotr(d ^ a, 8);  c += d; b = rotr(b ^ c, 7);
        }
    for (unsigned i = 0; i < 8; i++) s.h[i] ^= v[i] ^ v[i + 8];
}

void b2_update(B2& s, const uint8_t* p, unsigned n) {
    while (n--) {
        if (s.n == 64) { s.t += 64; b2_compress(s, false); s.n = 0; }
        s.buf[s.n++] = *p++;
    }
}

// Overwritten for good: a plain memset of a buffer nobody reads again may be dropped
void wipe(void* p, unsigned n) {
    volatile uint8_t* v = static_cast<volatile uint8_t*>(p);
    while (n--) *v++ = 0;
}

}  // namespace

static void b2_run(B2& s, uint8_t* out, unsigned outlen, const uint8_t* key, unsigned keylen,
                   const uint8_t* a, unsigned an, const uint8_t* b, unsigned bn) {
    for (unsigned i = 0; i < 8; i++) s.h[i] = IV[i];
    s.h[0] ^= 0x01010000u ^ (keylen << 8) ^ outlen;
    s.t = 0;
    s.n = 0;
    memset(s.buf, 0, 64);
    if (keylen) { memcpy(s.buf, key, keylen); s.n = 64; }   // the key is the first block
    b2_update(s, a, an);
    b2_update(s, b, bn);
    s.t += s.n;
    memset(s.buf + s.n, 0, 64 - s.n);
    b2_compress(s, true);
    for (unsigned i = 0; i < outlen; i++) out[i] = (uint8_t)(s.h[i >> 2] >> (8 * (i & 3)));
}

void blake2s(uint8_t* out, unsigned outlen, const uint8_t* key, unsigned keylen,
             const uint8_t* a, unsigned an, const uint8_t* b, unsigned bn) {
    b2_run(g_work[core()].b2, out, outlen, key, keylen, a, an, b, bn);
}

void chacha20(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, uint8_t* data, unsigned n) {
    uint32_t s[16], x[16];
    s[0] = 0x61707865; s[1] = 0x3320646E; s[2] = 0x79622D32; s[3] = 0x6B206574;   // "expand 32-byte k"
    for (unsigned i = 0; i < 8; i++) s[4 + i] = le32(key + 4 * i);
    s[12] = counter;
    for (unsigned i = 0; i < 3; i++) s[13 + i] = le32(nonce + 4 * i);
    for (unsigned off = 0; off < n; off += 64, s[12]++) {
        memcpy(x, s, sizeof(x));
        for (unsigned r = 0; r < 20; r++) {             // 10 x (columns, diagonals)
            for (unsigned g = (r & 1) * 4, e = g + 4; g < e; g++) {
                const uint8_t* q = QUAD[g];
                uint32_t &a = x[q[0]], &b = x[q[1]], &c = x[q[2]], &d = x[q[3]];
                a += b; d = rotl(d ^ a, 16); c += d; b = rotl(b ^ c, 12);
                a += b; d = rotl(d ^ a, 8);  c += d; b = rotl(b ^ c, 7);
            }
        }
        for (unsigned i = 0; i < 64 && off + i < n; i++)
            data[off + i] ^= (uint8_t)((x[i >> 2] + s[i >> 2]) >> (8 * (i & 3)));
    }
    wipe(s, sizeof(s));
    wipe(x, sizeof(x));
}

// -------------------- the value --------------------

// Public by necessity (the source is open): it separates this use of the
// hash from any other; what makes the key this card's is the board ID
static const uint8_t FW_KEY[32] = {
    0xAA, 0x5A, 0xFC, 0xDD, 0x41, 0xB8, 0xC7, 0x27, 0xD2, 0x85, 0x22, 0x4A, 0x8F, 0x3C, 0x09, 0x48,
    0x93, 0x8D, 0x6C, 0x22, 0x21, 0x09, 0x84, 0xFD, 0xAE, 0xFB, 0x81, 0x4F, 0x32, 0x70, 0xBA, 0xCE
};
static const char L_NON[] = "MZPico wifi v1 non";
static const char L_ENC[] = "MZPico wifi v1 enc";
static const char L_MAC[] = "MZPico wifi v1 mac";

static void derive(Work& w, const char* label) {
    board_id(w.id);
    b2_run(w.b2, w.key, 32, FW_KEY, 32, reinterpret_cast<const uint8_t*>(label), (unsigned)strlen(label), w.id, 8);
}

static void mac(Work& w, uint8_t tag[16]) {
    derive(w, L_MAC);
    b2_run(w.b2, tag, 16, w.key, 32, reinterpret_cast<const uint8_t*>("v1"), 2, w.raw, 76);
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

static int b64_val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '-') return 62;
    if (c == '_') return 63;
    return -1;
}

bool encode(const char* pass, char out[ENC_LEN + 1]) {
    const size_t len = strlen(pass);
    if (!len || len > PASS_MAX) return false;
    Work& w = g_work[core()];
    memset(w.plain, 0, 64);
    w.plain[0] = (uint8_t)len;
    memcpy(w.plain + 1, pass, len);
    random16(w.rnd);
    derive(w, L_NON);
    b2_run(w.b2, w.raw, 12, w.key, 32, w.rnd, 16, w.plain, 64);
    memcpy(w.raw + 12, w.plain, 64);
    derive(w, L_ENC);
    chacha20(w.key, w.raw, 0, w.raw + 12, 64);
    mac(w, w.raw + 76);
    char* o = out;
    *o++ = 'v'; *o++ = '1'; *o++ = ':';
    for (unsigned i = 0; i < 92; i += 3) {                 // 30 groups of 3, then 2 bytes
        const uint32_t v = (uint32_t)w.raw[i] << 16 | (uint32_t)w.raw[i + 1] << 8 | (i + 2 < 92 ? w.raw[i + 2] : 0);
        *o++ = B64[v >> 18]; *o++ = B64[(v >> 12) & 63]; *o++ = B64[(v >> 6) & 63];
        if (i + 2 < 92) *o++ = B64[v & 63];
    }
    *o = 0;
    wipe(&w, sizeof(w));
    return true;
}

int decode(const char* enc, char out[PASS_MAX + 1]) {
    out[0] = 0;
    if (strncmp(enc, "v1:", 3) || strlen(enc) != ENC_LEN) return -1;
    Work& w = g_work[core()];
    const char* p = enc + 3;
    for (unsigned i = 0; i < 92; i += 3) {
        const bool tail = i + 2 >= 92;
        uint32_t v = 0;
        for (unsigned k = 0; k < (tail ? 3u : 4u); k++) {
            const int d = b64_val(*p++);
            if (d < 0) return -1;
            v = v << 6 | (uint32_t)d;
        }
        if (tail) { if (v & 3) return -1; v <<= 6; }       // one way to write a value
        w.raw[i] = (uint8_t)(v >> 16);
        w.raw[i + 1] = (uint8_t)(v >> 8);
        if (!tail) w.raw[i + 2] = (uint8_t)v;
    }
    mac(w, w.tag);
    uint8_t diff = 0;
    for (unsigned i = 0; i < 16; i++) diff |= (uint8_t)(w.tag[i] ^ w.raw[76 + i]);
    int r = -2;
    if (!diff) {
        derive(w, L_ENC);
        chacha20(w.key, w.raw, 0, w.raw + 12, 64);
        const unsigned len = w.raw[12];
        // the check passed, so this is what encode() wrote: 1-63 bytes
        if (len && len <= PASS_MAX && !memchr(w.raw + 13, 0, len)) {
            memcpy(out, w.raw + 13, len);
            out[len] = 0;
            r = 0;
        }
    }
    wipe(&w, sizeof(w));
    return r;
}

// -------------------- boot --------------------

static char g_boot_enc[ENC_LEN + 2];        // core 1 writes (boot), core 0 reads (first join)
static volatile bool g_boot_pending = false;
static volatile bool g_unreadable = false;

void boot(const char* plain, const char* enc) {
    if ((plain && plain[0]) || !enc || !enc[0]) return;
    strncpy(g_boot_enc, enc, sizeof(g_boot_enc) - 1);   // longer than a v1 value: decode() refuses it
    g_boot_enc[sizeof(g_boot_enc) - 1] = 0;
    __asm volatile("" ::: "memory");
    g_boot_pending = true;
}

bool boot_resolve(char* pass, unsigned n) {
    if (!g_boot_pending) return false;
    g_boot_pending = false;
    char out[PASS_MAX + 1];
    const bool ok = n > PASS_MAX && decode(g_boot_enc, out) == 0;
    if (ok) memcpy(pass, out, PASS_MAX + 1);
    else g_unreadable = true;
    wipe(out, sizeof(out));
    return ok;
}

bool unreadable() { return g_unreadable; }
void set_unreadable(bool v) { g_unreadable = v; }
void cancel_boot() { g_boot_pending = false; }

}  // namespace wifi_secret
#endif  // MZPICO_WIFI_SECRET
