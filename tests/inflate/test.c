// Host test of src/inflate.c: reads "<packed> <plain>" file pairs, unpacks
// in pieces of several sizes (and with skips), compares; then feeds cut and
// damaged input, which must end without a crash and never give more bytes
// than the plain image has.
#include "inflate.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *slurp(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); rewind(f);
    uint8_t *b = malloc(*n + 1); if (fread(b, 1, *n, f) != *n) exit(2);
    fclose(f); return b;
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

int main(int argc, char **argv) {
    static inflate_t st;
    static const size_t pieces[] = { 1, 2, 3, 64, 255, 256, 1000, 4096, 5000, 100000 };
    int checks = 0;
    for (int a = 1; a + 1 < argc; a += 2) {
        size_t pn, qn;
        uint8_t *p = slurp(argv[a], &pn), *q = slurp(argv[a + 1], &qn);
        uint8_t *o = malloc(qn + 70000);
        for (unsigned k = 0; k < sizeof pieces / sizeof *pieces; k++) {
            inflate_start(&st, p, pn);
            size_t tot = 0, got;
            do { got = inflate_read(&st, o + tot, pieces[k]); tot += got; } while (got == pieces[k] && tot <= qn);
            CHECK(tot == qn && !memcmp(o, q, qn) && !inflate_failed(&st), "%s piece %zu: %zu of %zu", argv[a], pieces[k], tot, qn);
            checks++;
        }
        // skip to a position, then read: as a seek does
        for (size_t pos = 0; pos < qn; pos += qn / 7 + 1) {
            inflate_start(&st, p, pn);
            size_t sk = inflate_read(&st, NULL, pos);
            size_t got = inflate_read(&st, o, 300);
            size_t want = qn - pos < 300 ? qn - pos : 300;
            CHECK(sk == pos && got == want && !memcmp(o, q + pos, want) && inflate_tell(&st) == pos + want, "%s skip %zu", argv[a], pos);
            checks++;
        }
        // cut input: fewer bytes, flagged, no more than the plain size
        for (size_t cut = 0; cut < pn; cut += pn / 97 + 1) {
            inflate_start(&st, p, cut);
            size_t tot = inflate_read(&st, o, qn + 60000);
            CHECK(tot <= qn && inflate_failed(&st) && !memcmp(o, q, tot), "%s cut %zu gave %zu", argv[a], cut, tot);
            checks++;
        }
        // damaged input: must stop (bounded output), no crash
        uint8_t *d = malloc(pn);
        unsigned seed = 12345;
        for (int t = 0; t < 400; t++) {
            memcpy(d, p, pn);
            for (int j = 0; j < 3; j++) { seed = seed * 1103515245u + 12345u; d[(seed >> 8) % pn] ^= (uint8_t)(1u << (seed >> 28 & 7)); }
            inflate_start(&st, d, pn);
            size_t tot = 0, got;
            do { got = inflate_read(&st, o, 4096); tot += got; } while (got == 4096 && tot < 64u * 1024 * 1024);
            CHECK(tot < 64u * 1024 * 1024, "%s damaged %d runs on", argv[a], t);
            checks++;
        }
        free(d); free(o); free(p); free(q);
    }
    // an incomplete literal/length code is no code (zlib: "invalid literal/
    // lengths set"); one code of one bit is
    { static const uint8_t bad[] = { 0x05, 0xc0, 0x01, 0x09, 0x00, 0x00, 0x00, 0x80, 0xa0, 0xff, 0xaf, 0x03 };
      static const uint8_t good[] = { 0x05, 0xc0, 0x01, 0x09, 0x00, 0x00, 0x00, 0x80, 0xa0, 0xff, 0xaf, 0x05 };
      uint8_t o[16];
      inflate_start(&st, bad, sizeof bad); size_t n = inflate_read(&st, o, sizeof o);
      CHECK(n == 0 && inflate_failed(&st), "incomplete code: %zu bytes, failed %d", n, inflate_failed(&st));
      inflate_start(&st, good, sizeof good); inflate_read(&st, o, sizeof o);
      CHECK(!inflate_failed(&st), "one code of one bit is valid");
      checks += 2; }
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
