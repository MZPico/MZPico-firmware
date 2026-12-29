// Streaming inflate (RFC 1951, raw deflate) for images kept packed in flash:
// the embedded Z80 programs (#73) and the WiFi chip firmware (#72).
//
// The input is one block of memory; the output is pulled in pieces of any
// size. The history is a ring of INFLATE_WIN bytes inside the state, so the
// packer must not look back further than that (zlib: wbits = -12).
// No allocation, no globals: one inflate_t per stream, about 5.1 KB.
// Stack: under 100 bytes (nothing large is a local: it runs on the 4 KB
// core stacks, under a bus handler and under the WiFi start).
#ifndef MZPICO_INFLATE_H
#define MZPICO_INFLATE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define INFLATE_WIN_BITS 12
#define INFLATE_WIN (1u << INFLATE_WIN_BITS)

typedef struct {
    const uint8_t *in, *in_end;
    uint32_t wr, rd;            // bytes unpacked / bytes handed out
    uint16_t stored;            // bytes left in a stored block
    uint8_t bits, nbits;        // bit buffer (one input byte)
    uint8_t state, last;
    uint16_t lcnt[16], lsym[288];   // literal/length code
    uint16_t dcnt[16], dsym[30];    // distance code
    uint8_t len[288 + 32];          // code lengths while a block's codes are built
    uint8_t win[INFLATE_WIN];
} inflate_t;

// Start (or start again) at the first byte of a packed image
void inflate_start(inflate_t *s, const uint8_t *packed, size_t packed_len);

// The next n unpacked bytes into out; out == NULL skips them. Returns how
// many there were: fewer than n at the end of the image or on bad input
size_t inflate_read(inflate_t *s, uint8_t *out, size_t n);

// True when the input was not a valid packed image (also: cut short)
bool inflate_failed(const inflate_t *s);

// Unpacked bytes handed out so far
static inline uint32_t inflate_tell(const inflate_t *s) { return s->rd; }

#ifdef __cplusplus
}
#endif
#endif
