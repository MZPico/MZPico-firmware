#pragma once
// The WiFi password in mzpico.ini, scrambled (Pico W builds):
//
//   [cloud] wifi_password_enc=v1:<123 characters of base64url>
//
// The value can only be decoded by the card that wrote it: the key comes
// from a constant of the firmware and the Pico's unique board ID. This keeps
// the password out of a shared ini / SD card / screenshot. It does NOT
// protect against someone holding the card (the firmware is open, the ID is
// readable - it is even shown on the Settings Card page).
//
// v1, all of it in wifi_secret.cpp (no library):
//   K(label) = BLAKE2s-256(key = firmware constant, label || board ID)
//   P        = length byte || password || zero padding, 64 bytes (the value
//              does not tell the password's length)
//   N        = BLAKE2s-96(key = K("MZPico wifi v1 non"), 16 random bytes || P)
//   C        = P xor ChaCha20(K("MZPico wifi v1 enc"), N, counter 0)
//   T        = BLAKE2s-128(key = K("MZPico wifi v1 mac"), "v1" || N || C)
//   value    = "v1:" || base64url(N || C || T)        (92 bytes, no padding)
// T is checked before anything is decoded: another card's value, or a
// damaged one, is reported - never turned into a garbage password.
//
// The plain key keeps working: a non-empty [cloud] wifi_password wins over
// wifi_password_enc (someone edited the file on a PC). The plain line is
// replaced by the scrambled one when the WiFi page saves a network, when a
// password is typed in All settings and when Settings is opened (never at boot:
// no ini write before listen_loop).
#include <stdint.h>
#include <strings.h>

#if defined(USE_PICO_W) || defined(WIFI_SECRET_SIM)
#define MZPICO_WIFI_SECRET 1
#endif

namespace wifi_secret {

constexpr unsigned PASS_MAX = 63;          // WPA limit
constexpr unsigned ENC_LEN = 126;          // "v1:" + 123
constexpr char MASK[] = "********";        // what the Z80 gets instead of a stored password
constexpr char KEY_PLAIN[] = "wifi_password";
constexpr char KEY_ENC[] = "wifi_password_enc";

// Which of the two keys `key` of section `sec` is: 0 neither, 1 the plain
// one, 2 the scrambled one
inline int is_key(const char* sec, const char* key) {
    if (strcasecmp(sec, "cloud")) return 0;
    if (!strcasecmp(key, KEY_PLAIN)) return 1;
    if (!strcasecmp(key, KEY_ENC)) return 2;
    return 0;
}

// Hash and cipher (public for the known-answer tests). The message of
// blake2s is a || b; keylen 0 = unkeyed; outlen 1-32.
void blake2s(uint8_t* out, unsigned outlen, const uint8_t* key, unsigned keylen,
             const uint8_t* a, unsigned an, const uint8_t* b, unsigned bn);
void chacha20(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, uint8_t* data, unsigned n);

// pass (1-63 bytes) -> out; false: empty or too long. Each call gives
// another value (random nonce). Either core.
bool encode(const char* pass, char out[ENC_LEN + 1]);
// 0 = decoded into out; -1 = not a v1 value; -2 = the check failed (written
// by another card, or damaged). Either core.
int decode(const char* enc, char out[PASS_MAX + 1]);

// Boot. Core 1, before listen_loop: only remembers the scrambled value
// (a copy of at most 127 bytes; nothing is computed there). A non-empty
// plain password wins: the scrambled one is then ignored.
void boot(const char* plain, const char* enc);
// Core 0, before the first join: decodes what boot() remembered. True = a
// password was written to pass (n >= 64). A value that fails its check
// leaves pass alone and sets unreadable().
bool boot_resolve(char* pass, unsigned n);
// A stored password that this card cannot read (SD card moved from another
// MZPico, or a damaged value): no join is tried, WIFISTATUS reports it
bool unreadable();
void set_unreadable(bool v);
// New credentials at run time (WIFISET, core 1, BEFORE cloud_wifi_change):
// what boot() remembered must not replace them at a later first join
void cancel_boot();

#ifdef WIFI_SECRET_SIM
// Host tests: the board ID, and the random source (nullptr = /dev/urandom)
extern uint8_t sim_board_id[8];
extern void (*sim_random)(uint8_t* out, unsigned n);
#endif

}  // namespace wifi_secret
