#pragma once
// Who may use the web interface (docs/design/web-interface.md, "Security").
// Core 0 only, but for boot().
//
// The password never comes to the card. What is stored is a record of
//   salt (8 random bytes, the browser's) and H1 = SHA-256(salt || password)
// scrambled like the WiFi password ([cloud] web_password_enc, wifi_secret.hpp).
//
//   hello    the card gives the salt and a nonce (16 random bytes, one use,
//            60 s)
//   login    the browser sends proof = SHA-256(H1 || nonce); the card, which
//            has H1, checks it and gives a token (16 random bytes) that goes
//            with every call. Two sessions; one idle for 10 minutes ends; a
//            third login ends the one idle longest.
//   pair     sets the record. Allowed with the code Setup's Receive page
//            shows while it waits (rest_api.cpp checks that): whoever sets
//            or replaces the password stands at the MZ-800.
//
// What this does not do: plain HTTP - someone listening on the network sees
// the token (and can use it while the session lives), and can try passwords
// against a recorded hello/login at leisure (SHA-256 is fast). H1 is as good
// as the password for this card; it never leaves it.
#include <stddef.h>
#include <stdint.h>

namespace wa {

constexpr unsigned SALT = 8, HASH = 32, NONCE = 16, TOKEN = 16, REC = SALT + HASH;
constexpr unsigned REC_TEXT = 54;                   // base64url of REC bytes
constexpr uint32_t NONCE_MS = 60 * 1000, IDLE_MS = 10 * 60 * 1000, FAIL_MS = 1000;

// Boot, core 1, before core 0 serves: the scrambled record of the ini is
// remembered (a copy; nothing is computed here)
void boot(const char* enc);

bool is_set();
void hello(uint8_t salt[SALT], uint8_t nonce[NONCE]);       // salt: zeros when nothing is set
enum Login : uint8_t { L_OK, L_NO, L_WAIT };                // L_WAIT: a failed try was less than a second ago
Login login(const uint8_t proof[HASH], uint8_t token[TOKEN]);
bool session(const uint8_t token[TOKEN]);                   // true: it lives (and is not idle now)
void logout(const uint8_t token[TOKEN]);
// The record as the ini stores it (before scrambling), and back
void record_text(const uint8_t rec[REC], char out[REC_TEXT + 1]);
// The record is this one now (the job that wrote the ini said so): every
// session ends, the caller gets the first new one
void paired(const uint8_t rec[REC], uint8_t token[TOKEN]);

// SHA-256 of a || b (mbedtls on the card)
void sha256(const uint8_t* a, size_t an, const uint8_t* b, size_t bn, uint8_t out[HASH]);

}  // namespace wa
