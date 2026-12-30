#pragma once
// Who may use the web interface (docs/design/web-interface.md, "Security").
// Core 0 only, but for boot().
//
// The password never comes to the card. What is stored is a record of
//   salt (8 random bytes, the browser's) and H1 = SHA-256(salt || password)
// scrambled like the WiFi password ([cloud] web_password_enc, wifi_secret.hpp).
//
//   hello    the card gives the salt and a nonce (16 bytes, 60 s, good for
//            one login, bound to the asker's address; the card keeps nothing
//            for it, so nobody's hellos take anybody else's)
//   login    the browser sends the nonce and proof = SHA-256(H1 || nonce);
//            the card, which has H1, checks it and gives a token (16 random
//            bytes) that goes with every call from that address. Two
//            sessions; one idle for 10 minutes ends, and any after 12 hours;
//            a third login ends the one idle longest.
//   pair     sets the record. Allowed with the code Setup's Receive page
//            shows while it waits (rest_api.cpp checks that): whoever sets
//            or replaces the password stands at the MZ-800.
//
// What this does not do: plain HTTP. Someone listening on the network
//   - sees the token (and can use it from the same address while the session
//     lives),
//   - can try passwords against a recorded hello/login at leisure (SHA-256
//     is fast),
//   - and, listening while the password is SET, sees the salt and H1 - which
//     is as good as the password for this card until it is set anew.
#include <stddef.h>
#include <stdint.h>

namespace wa {

constexpr unsigned SALT = 8, HASH = 32, NONCE = 16, TOKEN = 16, REC = SALT + HASH;
constexpr unsigned REC_TEXT = 54;                   // base64url of REC bytes
constexpr uint32_t NONCE_MS = 60 * 1000, IDLE_MS = 10 * 60 * 1000, LIFE_MS = 12 * 60 * 60 * 1000, FAIL_MS = 1000;

// Boot, core 1, before core 0 serves: the scrambled record of the ini is
// remembered (a copy; nothing is computed here)
void boot(const char* enc);

// `peer`: the asker's IPv4 address. A nonce and a session are good from the
// address they were given to. After a wrong login that address waits a
// second; wrong logins of all addresses together are held to five at once
// and one every two seconds after - but for an address that logged in since
// power-on, which only ever waits for its own.
bool is_set();
void hello(uint32_t peer, uint8_t salt[SALT], uint8_t nonce[NONCE]);    // salt: zeros when nothing is set
enum Login : uint8_t { L_OK, L_NO, L_WAIT };                // L_WAIT: too soon after a wrong try
Login login(uint32_t peer, const uint8_t nonce[NONCE], const uint8_t proof[HASH], uint8_t token[TOKEN]);
bool session(uint32_t peer, const uint8_t token[TOKEN]);    // true: it lives (and is not idle now)
void tick();                                                // about every second: ends what is over
void logout(const uint8_t token[TOKEN]);
void open_session(uint32_t peer, uint8_t token[TOKEN]);                    // for the browser that just set the password
// The record as the ini stores it (before scrambling)
void record_text(const uint8_t rec[REC], char out[REC_TEXT + 1]);
// The record the card stored (the snapshot's): it is the one checked from
// now on, and every session of the old one ends. false: not a record
bool stored(const char* text);

// SHA-256 of a || b (mbedtls on the card)
void sha256(const uint8_t* a, size_t an, const uint8_t* b, size_t bn, uint8_t out[HASH]);

}  // namespace wa
