// Host test of the packed WiFi firmware (#72): the generated header and
// src/wifi_fw.c against the SDK's own image, through the same calls the
// driver's upload loop makes (64-byte blocks from 0 to the padded length).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CYW43_RESOURCE_ATTRIBUTE
#include "mzpico_cyw43_fw.h"

extern const unsigned char *ref_image;
extern const size_t ref_image_len, ref_fw_len, ref_clm_len;

// malloc of wifi_fw.c, counted and made to fail on demand (-Wl,--wrap)
void *__real_malloc(size_t); void __real_free(void *);
static int live, fail_next, mallocs;
void *__wrap_malloc(size_t n) { if (fail_next) { fail_next = 0; return NULL; } mallocs++; live++; return __real_malloc(n); }
void __wrap_free(void *p) { if (p) live--; __real_free(p); }

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
#define PAD(len) (((len) + 3) & ~3u)        // CYW43_WRITE_BYTES_PAD of the SPI bus

static int upload(size_t stop_at) {         // 0: all of it
    size_t total = PAD(CYW43_WIFI_FW_LEN), bad = 0;
    for (size_t off = 0; off < total; off += 64) {
        if (stop_at && off >= stop_at) return 1;
        size_t sz = total - off < 64 ? total - off : 64;
        const uint8_t *b = mzpico_cyw43_fw_block(mzpico_cyw43_fw_packed, sizeof mzpico_cyw43_fw_packed, off, sz, total);
        if (!b) return -1;
        if (((uintptr_t)b & 3) || memcmp(b, ref_image + off, sz)) bad++;
    }
    return bad ? -2 : 0;
}

int main(void) {
    CHECK(CYW43_WIFI_FW_LEN == ref_fw_len && CYW43_CLM_LEN == ref_clm_len, "lengths are the SDK's");
    CHECK(sizeof mzpico_cyw43_fw_packed < ref_fw_len * 2 / 3, "the firmware is packed (%zu of %zu)", sizeof mzpico_cyw43_fw_packed, ref_fw_len);
    size_t clm_at = (ref_fw_len + 511) & ~511u;
    CHECK(sizeof mzpico_cyw43_clm == ref_clm_len && !memcmp(mzpico_cyw43_clm, ref_image + clm_at, ref_clm_len), "the CLM blob is the SDK's");
    CHECK(PAD(ref_fw_len) <= clm_at, "the padded upload ends before the CLM blob");
    int z = 1; for (size_t i = ref_fw_len; i < PAD(ref_fw_len); i++) if (ref_image[i]) z = 0;
    CHECK(z, "the SDK pads the upload with zeros, as the packed one does");

    CHECK(upload(0) == 0, "every block of the upload is the SDK's image");
    CHECK(live == 0 && mallocs == 1, "one block of heap, given back after the last block (%d live, %d taken)", live, mallocs);
    CHECK(upload(0) == 0 && live == 0, "a second start (WiFi off and on) uploads the same");
    CHECK(upload(100000) == 1 && live == 1, "an upload broken off keeps its state");
    CHECK(upload(0) == 0 && live == 0 && mallocs == 3, "and the next start reuses it from the first byte");
    fail_next = 1;
    CHECK(upload(0) == -1 && live == 0, "no heap: the upload fails at the first block");
    CHECK(upload(0) == 0 && live == 0, "and works again when there is");
    // a block out of order is refused and nothing is left behind
    mzpico_cyw43_fw_block(mzpico_cyw43_fw_packed, sizeof mzpico_cyw43_fw_packed, 0, 64, PAD(CYW43_WIFI_FW_LEN));
    CHECK(mzpico_cyw43_fw_block(mzpico_cyw43_fw_packed, sizeof mzpico_cyw43_fw_packed, 128, 64, PAD(CYW43_WIFI_FW_LEN)) == NULL && live == 0, "a block out of order is refused");
    CHECK(mzpico_cyw43_fw_block(mzpico_cyw43_fw_packed, sizeof mzpico_cyw43_fw_packed, 64, 64, PAD(CYW43_WIFI_FW_LEN)) == NULL, "and so is going on after it");
    printf("wifi_fw: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
