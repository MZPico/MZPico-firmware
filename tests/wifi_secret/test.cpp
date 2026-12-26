// Host test of src/wifi_secret.cpp: the primitives against their RFC
// vectors, the v1 value against values computed independently (Python
// hashlib + openssl, see the comment at GOLD), round trips, another card,
// damage, and the value through the real iniparser.
#include "wifi_secret.hpp"
extern "C" {
#include "iniparser.h"
}
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <string>

static int checks, fails;
static void check(bool ok, const char* fmt, ...) {
    checks++;
    if (ok) return;
    fails++;
    va_list ap;
    va_start(ap, fmt);
    printf("FAIL ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}
#define CHECK(c, ...) check((c), __VA_ARGS__)

static std::string hex(const uint8_t* p, unsigned n) {
    std::string o;
    char b[3];
    for (unsigned i = 0; i < n; i++) { snprintf(b, sizeof(b), "%02x", p[i]); o += b; }
    return o;
}

static uint8_t fixed_rnd[16];
static void fixed_random(uint8_t* out, unsigned n) { memcpy(out, fixed_rnd, n); }

int main() {
    using namespace wifi_secret;
    uint8_t out[32], k[32], msg[255];
    for (unsigned i = 0; i < 32; i++) k[i] = (uint8_t)i;
    for (unsigned i = 0; i < 255; i++) msg[i] = (uint8_t)i;

    // --- BLAKE2s: RFC 7693 appendix B, and the reference keyed KAT (blake2s-kat.txt: first and last entry)
    blake2s(out, 32, nullptr, 0, (const uint8_t*)"abc", 3, nullptr, 0);
    CHECK(hex(out, 32) == "508c5e8c327c14e2e1a72ba34eeb452f37458b209ed63a294d999b4c86675982", "BLAKE2s abc: %s", hex(out, 32).c_str());
    blake2s(out, 32, k, 32, nullptr, 0, nullptr, 0);
    CHECK(hex(out, 32) == "48a8997da407876b3d79c0d92325ad3b89cbb754d86ab71aee047ad345fd2c49", "BLAKE2s keyed, empty: %s", hex(out, 32).c_str());
    blake2s(out, 32, k, 32, msg, 255, nullptr, 0);
    CHECK(hex(out, 32) == "3fb735061abc519dfe979e54c1ee5bfad0a9d858b3315bad34bde999efd724dd", "BLAKE2s keyed, 255 bytes: %s", hex(out, 32).c_str());
    // a full block (the last block is not compressed early), a message in two parts, a short digest
    blake2s(out, 32, k, 32, msg, 64, nullptr, 0);
    CHECK(hex(out, 32) == "8975b0577fd35566d750b362b0897a26c399136df07bababbde6203ff2954ed4", "BLAKE2s keyed, 64 bytes: %s", hex(out, 32).c_str());
    blake2s(out, 16, k, 32, msg, 7, msg + 7, 58);
    CHECK(hex(out, 16) == "811ff8686d23a435ecbd0bdafcd27b1b", "BLAKE2s-128 keyed, 65 bytes in two parts: %s", hex(out, 16).c_str());

    // --- ChaCha20: RFC 8439 2.3.2 (the block: key 00..1f, nonce 00 00 00 09 00 00 00 4a 00 00 00 00, counter 1)
    {
        const uint8_t n1[12] = {0, 0, 0, 9, 0, 0, 0, 0x4a, 0, 0, 0, 0};
        uint8_t ks[64] = {0};
        chacha20(k, n1, 1, ks, 64);
        CHECK(hex(ks, 64) == "10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e"
                             "d2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e", "ChaCha20 block: %s", hex(ks, 64).c_str());
        // 2.4.2: 114 bytes (two blocks, the second partial), nonce 00 00 00 00 00 00 00 4a 00 00 00 00
        const uint8_t n2[12] = {0, 0, 0, 0, 0, 0, 0, 0x4a, 0, 0, 0, 0};
        char text[] = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
        chacha20(k, n2, 1, (uint8_t*)text, 114);
        CHECK(hex((uint8_t*)text, 114) == "6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0b"
                                          "f91b65c5524733ab8f593dabcd62b3571639d624e65152ab8f530c359f0861d8"
                                          "07ca0dbf500d6a6156a38e088a22b65e52bc514d16ccf806818ce91ab7793736"
                                          "5af90bbf74a35be6b40b8eedf2785e42874d", "ChaCha20 sunscreen");
    }

    // --- GOLD: the v1 value, computed outside this code (the board ID
    // e6 60 58 38 83 12 34 56, random bytes 00..0f / 10..1f):
    //   K(l) = hashlib.blake2s(l + ID, key=FW).digest();  P = bytes([len]) + pw + zeros to 64
    //   N = hashlib.blake2s(rnd + P, key=K(b"MZPico wifi v1 non"), digest_size=12).digest()
    //   C = openssl enc -chacha20 -K K(b"MZPico wifi v1 enc") -iv 00000000||N  < P
    //   T = hashlib.blake2s(b"v1" + N + C, key=K(b"MZPico wifi v1 mac"), digest_size=16).digest()
    //   "v1:" + base64.urlsafe_b64encode(N + C + T) without "="
    char enc[ENC_LEN + 1], enc2[ENC_LEN + 1], pw[PASS_MAX + 1];
    sim_random = fixed_random;
    for (unsigned i = 0; i < 16; i++) fixed_rnd[i] = (uint8_t)i;
    CHECK(encode("correct horse", enc) && !strcmp(enc, "v1:ekhkbg9zJwgBRPjODGW7wiQFxiXe-77mSeTgnXRDG_DAwQB9vwqEv3RURUcjg_oQ3Tt5BGwFLUtgom-yFlRjSBIRdcq6_i1qVSuhlbhRCHjpzzgPbr3OSLlgkGA"), "gold 1: %s", enc);
    {
        char p63[64];
        for (unsigned i = 0; i < 63; i++) p63[i] = (char)(0x80 + i);
        p63[63] = 0;
        for (unsigned i = 0; i < 16; i++) fixed_rnd[i] = (uint8_t)(16 + i);
        CHECK(encode(p63, enc) && !strcmp(enc, "v1:Y_AMqLcJa_cqpp7QWFXadOL_wv77kesiOnaYGPfOs9mvFXz23X-NTiOanosBPCaX2vk3eYy0irCgdxVpMFBirQBC_5M0fhXbNzYrvciTzTuWvUF-ppCtbVUzVmQ"), "gold 2 (63 bytes above 0x7f): %s", enc);
        CHECK(decode(enc, pw) == 0 && !memcmp(pw, p63, 64), "gold 2 decodes");
    }
    // the same random bytes with another password: another nonce (no shared keystream)
    encode("correct horse", enc); encode("correct horsf", enc2);
    CHECK(strncmp(enc + 3, enc2 + 3, 16) != 0, "the nonce depends on the password");
    sim_random = nullptr;

    // --- round trips: 1, 8, 63 characters; 0 and 64 are refused
    for (unsigned len : {1u, 8u, 13u, 62u, 63u}) {
        std::string p;
        for (unsigned i = 0; i < len; i++) p += (char)('!' + (i * 7 + len) % 94);
        const bool ok = encode(p.c_str(), enc);
        CHECK(ok && strlen(enc) == ENC_LEN && !strncmp(enc, "v1:", 3), "encode %u: length %zu", len, strlen(enc));
        CHECK(decode(enc, pw) == 0 && p == pw, "round trip %u", len);
        // nothing the ini writer would quote, nothing iniparser would cut
        CHECK(strspn(enc + 3, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") == ENC_LEN - 3, "base64url only: %s", enc);
    }
    CHECK(!encode("", enc), "an empty password is not encoded (open network: no key)");
    CHECK(!encode(std::string(64, 'x').c_str(), enc), "64 characters are refused");
    // every value has the same length: it does not tell the password's
    encode("a", enc); encode(std::string(63, 'b').c_str(), enc2);
    CHECK(strlen(enc) == strlen(enc2), "one length for all passwords");

    // --- two saves of one password differ
    encode("the same password", enc); encode("the same password", enc2);
    CHECK(strcmp(enc, enc2) != 0, "two saves differ");
    CHECK(decode(enc, pw) == 0 && decode(enc2, pw) == 0 && !strcmp(pw, "the same password"), "both decode");

    // --- another card: detected, nothing decoded
    encode("my home network", enc);
    sim_board_id[7] ^= 1;
    strcpy(pw, "untouched?");
    CHECK(decode(enc, pw) == -2 && pw[0] == 0, "another card's value: check fails, output empty");
    sim_board_id[7] ^= 1;
    CHECK(decode(enc, pw) == 0 && !strcmp(pw, "my home network"), "back on its own card");

    // --- damage: any single character changed, anywhere in the value
    {
        unsigned caught = 0;
        for (unsigned i = 0; i < ENC_LEN; i++) {
            strcpy(enc2, enc);
            enc2[i] = enc2[i] == 'A' ? 'B' : 'A';
            if (!strcmp(enc2, enc)) continue;
            if (decode(enc2, pw) != 0 && pw[0] == 0) caught++;
            else printf("  not caught at %u\n", i);
        }
        CHECK(caught == ENC_LEN, "every changed character is caught (%u of %u)", caught, ENC_LEN);
        strcpy(enc2, enc); enc2[ENC_LEN - 1] = 0;
        CHECK(decode(enc2, pw) == -1, "a cut value");
        std::string longer = std::string(enc) + "A";
        CHECK(decode(longer.c_str(), pw) == -1, "a longer value");
        CHECK(decode("", pw) == -1 && decode("v2:abc", pw) == -1 && decode("plain text password", pw) == -1, "not a v1 value");
        strcpy(enc2, enc); enc2[50] = '+';
        CHECK(decode(enc2, pw) == -1, "a character outside base64url");
    }

    // --- boot: the plain key wins, the scrambled one is decoded later, a foreign one is reported
    {
        char pass[64] = "";
        encode("stored password", enc);
        boot("plain wins", enc);
        CHECK(!boot_resolve(pass, sizeof(pass)) && !pass[0] && !unreadable(), "plain present: the scrambled value is not used");
        boot("", "");
        CHECK(!boot_resolve(pass, sizeof(pass)) && !unreadable(), "no password at all (open network)");
        boot("", enc);
        CHECK(boot_resolve(pass, sizeof(pass)) && !strcmp(pass, "stored password") && !unreadable(), "scrambled only: decoded for the join");
        CHECK(!boot_resolve(pass, sizeof(pass)), "decoded once");
        sim_board_id[0] ^= 0x80;
        strcpy(pass, "");
        boot("", enc);
        CHECK(!boot_resolve(pass, sizeof(pass)) && !pass[0] && unreadable(), "another card: no password, reported");
        sim_board_id[0] ^= 0x80;
        set_unreadable(false);
        boot("", std::string(300, 'x').c_str());
        CHECK(!boot_resolve(pass, sizeof(pass)) && unreadable(), "an overlong value is unreadable, not an overflow");
        set_unreadable(false);
    }

    // --- through the real iniparser, as the firmware reads the file at boot
    {
        encode("p;a#s\"s w'o\\rd", enc);
        const char* path = "/tmp/wifi_secret_test.ini";
        FILE* f = fopen(path, "wb");
        fprintf(f, "[cloud]\r\nwifi_ssid=Home\r\nwifi_password_enc=%s\r\n[clock]\r\ntimezone=x\r\n", enc);
        fclose(f);
        dictionary* d = iniparser_load(path);
        const char* v = d ? iniparser_getstring(d, "cloud:wifi_password_enc", "") : "";
        CHECK(!strcmp(v, enc), "iniparser returns the value unchanged: '%s'", v);
        CHECK(decode(v, pw) == 0 && !strcmp(pw, "p;a#s\"s w'o\\rd"), "and it decodes");
        CHECK(is_key("Cloud", "WIFI_PASSWORD") == 1 && is_key("cloud", "wifi_password_enc") == 2 && !is_key("cloud", "wifi_ssid") && !is_key("clock", "wifi_password"), "is_key");
        if (d) iniparser_freedict(d);
        remove(path);
    }

    printf("wifi_secret: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
