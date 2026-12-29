// Streaming inflate: see inflate.h. Canonical Huffman decoding one bit at a
// time (counts per length + symbols in code order): small tables, small
// code, about 25 CPU cycles per packed bit - a 28 KB image in ~50 ms.
#include "inflate.h"

enum { ST_HEAD, ST_STORED, ST_CODES, ST_DONE, ST_ERR };

#define WIN_MASK (INFLATE_WIN - 1)
#define MAX_MATCH 258

static const uint16_t len_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const uint8_t len_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const uint16_t dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289,
    16385, 24577 };
static const uint8_t dist_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
static const uint8_t clen_order[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

static unsigned getbit(inflate_t *s) {
    if (!s->nbits) {
        if (s->in >= s->in_end) { s->state = ST_ERR; return 0; }
        s->bits = *s->in++;
        s->nbits = 8;
    }
    unsigned b = s->bits & 1;
    s->bits >>= 1;
    s->nbits--;
    return b;
}

static unsigned getbits(inflate_t *s, unsigned n) {
    unsigned v = 0;
    for (unsigned i = 0; i < n; i++) v |= getbit(s) << i;
    return v;
}

// Code lengths -> counts per length and symbols in code order.
// False for a set of lengths that is no code: over-subscribed, or with
// codes left unused - but for no code at all (a block without matches has no
// distance code) and one code of one bit, as zlib has it. `whole`: not even
// those (the code of the code lengths)
static bool build(uint16_t *cnt, uint16_t *sym, const uint8_t *len, unsigned n, bool whole) {
    uint16_t offs[16];
    for (unsigned i = 0; i < 16; i++) cnt[i] = 0;
    for (unsigned i = 0; i < n; i++) cnt[len[i]]++;
    cnt[0] = 0;
    int left = 1;
    unsigned sum = 0;
    for (unsigned i = 1; i < 16; i++) {
        left = (left << 1) - cnt[i];
        if (left < 0) return false;
        offs[i] = (uint16_t)sum;
        sum += cnt[i];
    }
    for (unsigned i = 0; i < n; i++)
        if (len[i]) sym[offs[len[i]]++] = (uint16_t)i;
    // (after the table is filled: the fixed distance code, 30 of 32 codes,
    // is used as it is whatever this says)
    return left == 0 || (!whole && (sum == 0 || (sum == 1 && cnt[1] == 1)));
}

// One symbol; 0xFFFF for a code that is not in the table
static unsigned decode(inflate_t *s, const uint16_t *cnt, const uint16_t *sym) {
    int cur = 0, sum = 0;
    for (unsigned len = 1; len < 16; len++) {
        cur = 2 * cur + (int)getbit(s);
        sum += cnt[len];
        cur -= cnt[len];
        if (cur < 0) return sym[sum + cur];
    }
    return 0xFFFF;
}

static void put(inflate_t *s, uint8_t b) {
    s->win[s->wr++ & WIN_MASK] = b;
}

static void fixed_codes(inflate_t *s) {
    uint8_t *len = s->len;
    unsigned i = 0;
    for (; i < 144; i++) len[i] = 8;
    for (; i < 256; i++) len[i] = 9;
    for (; i < 280; i++) len[i] = 7;
    for (; i < 288; i++) len[i] = 8;
    build(s->lcnt, s->lsym, len, 288, false);
    for (i = 0; i < 30; i++) len[i] = 5;
    build(s->dcnt, s->dsym, len, 30, false);   // 30 of 32: the fixed code is what it is
}

static bool dynamic_codes(inflate_t *s) {
    uint8_t *len = s->len;
    unsigned hlit = getbits(s, 5) + 257;
    unsigned hdist = getbits(s, 5) + 1;
    unsigned hclen = getbits(s, 4) + 4;
    if (hlit > 286 || hdist > 30) return false;

    for (unsigned i = 0; i < 19; i++) len[i] = 0;
    for (unsigned i = 0; i < hclen; i++) len[clen_order[i]] = (uint8_t)getbits(s, 3);
    // the code of the code lengths borrows the literal tables for a moment
    if (!build(s->lcnt, s->lsym, len, 19, true)) return false;

    unsigned n = 0;
    while (n < hlit + hdist) {
        unsigned sym = decode(s, s->lcnt, s->lsym);
        if (s->state == ST_ERR) return false;
        if (sym < 16) { len[n++] = (uint8_t)sym; continue; }
        unsigned rep, val = 0;
        if (sym == 16) {
            if (!n) return false;
            val = len[n - 1];
            rep = 3 + getbits(s, 2);
        } else if (sym == 17) rep = 3 + getbits(s, 3);
        else if (sym == 18) rep = 11 + getbits(s, 7);
        else return false;
        if (n + rep > hlit + hdist) return false;
        while (rep--) len[n++] = (uint8_t)val;
    }
    if (!len[256]) return false;        // no end-of-block code
    return build(s->lcnt, s->lsym, len, hlit, false) &&
           build(s->dcnt, s->dsym, len + hlit, hdist, false);
}

static void block_head(inflate_t *s) {
    s->last = (uint8_t)getbit(s);
    unsigned type = getbits(s, 2);
    if (s->state == ST_ERR) return;
    if (type == 0) {
        s->nbits = 0;                   // to the next whole byte
        unsigned len = getbits(s, 16), nlen = getbits(s, 16);
        if (s->state == ST_ERR) return;
        if ((len ^ nlen) != 0xFFFF) { s->state = ST_ERR; return; }
        s->stored = (uint16_t)len;
        s->state = ST_STORED;
    } else if (type == 1) {
        fixed_codes(s);
        s->state = ST_CODES;
    } else if (type == 2) {
        if (!dynamic_codes(s)) { s->state = ST_ERR; return; }
        if (s->state != ST_ERR) s->state = ST_CODES;
    } else {
        s->state = ST_ERR;
    }
}

static void block_end(inflate_t *s) {
    s->state = s->last ? ST_DONE : ST_HEAD;
}

// One step: a block header, one stored byte, or one literal / whole match.
// Never puts more than MAX_MATCH bytes
static void step(inflate_t *s) {
    if (s->state == ST_HEAD) { block_head(s); return; }
    if (s->state == ST_STORED) {
        if (!s->stored) { block_end(s); return; }
        if (s->in >= s->in_end) { s->state = ST_ERR; return; }
        put(s, *s->in++);
        s->stored--;
        return;
    }
    unsigned sym = decode(s, s->lcnt, s->lsym);
    if (s->state == ST_ERR) return;
    if (sym < 256) { put(s, (uint8_t)sym); return; }
    if (sym == 256) { block_end(s); return; }
    sym -= 257;
    if (sym >= 29) { s->state = ST_ERR; return; }
    unsigned len = len_base[sym] + getbits(s, len_extra[sym]);
    unsigned dsym = decode(s, s->dcnt, s->dsym);
    if (dsym >= 30) { s->state = ST_ERR; return; }
    uint32_t dist = dist_base[dsym] + getbits(s, dist_extra[dsym]);
    if (s->state == ST_ERR) return;
    if (dist > s->wr || dist > INFLATE_WIN) { s->state = ST_ERR; return; }
    while (len--) {
        s->win[s->wr & WIN_MASK] = s->win[(s->wr - dist) & WIN_MASK];
        s->wr++;
    }
}

void inflate_start(inflate_t *s, const uint8_t *packed, size_t packed_len) {
    s->in = packed;
    s->in_end = packed + packed_len;
    s->wr = s->rd = 0;
    s->stored = 0;
    s->bits = s->nbits = 0;
    s->last = 0;
    s->state = ST_HEAD;
}

size_t inflate_read(inflate_t *s, uint8_t *out, size_t n) {
    size_t got = 0;
    for (;;) {
        while (got < n && s->rd != s->wr) {
            uint8_t b = s->win[s->rd++ & WIN_MASK];
            if (out) out[got] = b;
            got++;
        }
        if (got == n || s->state >= ST_DONE) break;
        // only as far ahead as asked for, and never over bytes not handed out
        while (s->state < ST_DONE && s->wr - s->rd < n - got &&
               s->wr - s->rd <= INFLATE_WIN - MAX_MATCH)
            step(s);
    }
    return got;
}

bool inflate_failed(const inflate_t *s) {
    return s->state == ST_ERR;
}
