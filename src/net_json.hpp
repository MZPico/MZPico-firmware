// Tiny JSON helpers for the NET relay's flat one-line objects (both cores:
// core 0 reads "input" lines as they arrive, core 1 everything else).
// Not a parser: a key is found by its quoted name; values are integers,
// strings without escapes or true/false. The relays send `"key":value`
// (Cloudflare) or `"key": value` (relay.py); both are accepted.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static inline const char* json_find(const char* s, const char* key) {
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(s, pat);
    if (!p) return nullptr;
    p += strlen(pat);
    while (*p == ' ' || *p == ':') p++;
    return p;
}

static inline long json_int(const char* s, const char* key, long def) {
    const char* p = json_find(s, key);
    return p ? strtol(p, nullptr, 10) : def;
}

static inline int json_str(const char* s, const char* key, char* out, int n) {
    const char* p = json_find(s, key);
    int i = 0;
    if (!p || *p != '"') { out[0] = 0; return 0; }
    p++;
    while (*p && *p != '"' && i < n - 1) out[i++] = *p++;
    out[i] = 0;
    return i;
}

static inline bool json_bool(const char* s, const char* key) {
    const char* p = json_find(s, key);
    return p && !strncmp(p, "true", 4);
}

static inline int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

static inline int hex_decode(const char* hex, uint8_t* out, int max) {
    int n = 0;
    while (hex[0] && hex[1] && n < max) { out[n++] = (uint8_t)((hexval(hex[0]) << 4) | hexval(hex[1])); hex += 2; }
    return n;
}

static inline void hex_encode(const uint8_t* in, int n, char* out) {
    static const char d[] = "0123456789abcdef";
    while (n-- > 0) { *out++ = d[*in >> 4]; *out++ = d[*in & 15]; in++; }
    *out = 0;
}
