/* Raw DEFLATE decompression, for compressed disc images.
 *
 * PCSX-ReARMed reads PBP discs by inflating one block at a time:
 *
 *     inflateInit2(&z, -15);      // -15 == raw deflate, no zlib wrapper
 *     inflate(&z, Z_FINISH);      // whole block in, whole block out
 *
 * That is a ONE-SHOT decode of a complete buffer, not a stream carried across
 * calls, so none of zlib's z_stream machinery is needed -- which is the whole
 * reason a compact decoder is viable here. libpcsxcore's uncompress2_pcsx()
 * is redirected to psx_raw_inflate() when PSX_TINY_INFLATE is defined.
 *
 * Why bother: /temp0 holds 971MB, and the two discs are 727MB and 782MB raw.
 * Compressed to PBP they are 429MB and 529MB, which is the only arrangement
 * that fits both.
 *
 * Performance is a non-issue and that shapes the design. A block is 16 sectors
 * (37632 bytes) and the decoded block is CACHED, so only a block MISS costs
 * anything: roughly five per second at PS1 read rates, about 190KB/s of
 * inflate. Even a deliberately simple bit-at-a-time decoder is orders of
 * magnitude faster than that, so this favours being obviously correct over
 * being quick.
 *
 * Correctness is checked by tools/inflatetest.c, which fuzzes this against
 * zlib on random data, real disc blocks, and the degenerate cases (stored
 * blocks, empty input, truncated streams).
 */

#include "core.h"

#define MAXBITS   15
#define MAXLCODES 286
#define MAXDCODES 30
#define MAXCODES  (MAXLCODES + MAXDCODES)
#define FIXLCODES 288

struct inflate_state {
    const u8 *in;
    unsigned long inlen;
    unsigned long incnt;
    int bitbuf;
    int bitcnt;

    u8 *out;
    unsigned long outlen;
    unsigned long outcnt;
};

/* Canonical Huffman table: count[] holds how many codes of each length, and
   symbol[] the symbols in canonical order. */
struct huffman {
    short *count;
    short *symbol;
};

static int bits(struct inflate_state *s, int need) {
    long val = s->bitbuf;

    while (s->bitcnt < need) {
        if (s->incnt == s->inlen) return -1;     /* out of input */
        val |= (long)(s->in[s->incnt++]) << s->bitcnt;
        s->bitcnt += 8;
    }

    s->bitbuf = (int)(val >> need);
    s->bitcnt -= need;
    return (int)(val & ((1L << need) - 1));
}

/* Decode one symbol. Walks code lengths shortest-first, which is slow per
   symbol and completely adequate here -- see the note at the top. */
static int decode(struct inflate_state *s, const struct huffman *h) {
    int code = 0, first = 0, index = 0;

    for (int len = 1; len <= MAXBITS; len++) {
        int b = bits(s, 1);
        if (b < 0) return -1;
        code |= b;
        int count = h->count[len];
        if (code - count < first)                /* length len, symbol found */
            return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;                                   /* ran out of codes */
}

static int construct(struct huffman *h, const short *length, int n) {
    int symbol, len, left;
    short offs[MAXBITS + 1];

    for (len = 0; len <= MAXBITS; len++) h->count[len] = 0;
    for (symbol = 0; symbol < n; symbol++) h->count[length[symbol]]++;
    if (h->count[0] == n) return 0;              /* no codes at all */

    /* Check the set is not over-subscribed. */
    left = 1;
    for (len = 1; len <= MAXBITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return left;
    }

    offs[1] = 0;
    for (len = 1; len < MAXBITS; len++)
        offs[len + 1] = offs[len] + h->count[len];

    for (symbol = 0; symbol < n; symbol++)
        if (length[symbol] != 0) h->symbol[offs[length[symbol]]++] = (short)symbol;

    return left;                                 /* >0 means incomplete */
}

static int codes(struct inflate_state *s,
                 const struct huffman *lencode,
                 const struct huffman *distcode) {
    /* Length and distance bases/extra bits, from RFC 1951. */
    static const short lens[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const short lext[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const short dists[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
        8193, 12289, 16385, 24577 };
    static const short dext[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

    for (;;) {
        int symbol = decode(s, lencode);
        if (symbol < 0) return symbol;

        if (symbol < 256) {                      /* literal */
            if (s->outcnt == s->outlen) return 1;
            s->out[s->outcnt++] = (u8)symbol;
            continue;
        }
        if (symbol == 256) return 0;             /* end of block */

        symbol -= 257;
        if (symbol >= 29) return -1;
        int extra = bits(s, lext[symbol]);
        if (extra < 0) return -1;
        int len = lens[symbol] + extra;

        symbol = decode(s, distcode);
        if (symbol < 0) return symbol;
        extra = bits(s, dext[symbol]);
        if (extra < 0) return -1;
        unsigned dist = (unsigned)(dists[symbol] + extra);

        if (dist > s->outcnt) return -1;         /* before the start of output */
        if (s->outcnt + (unsigned long)len > s->outlen) return 1;

        for (int i = 0; i < len; i++) {
            s->out[s->outcnt] = s->out[s->outcnt - dist];
            s->outcnt++;
        }
    }
}

static int stored(struct inflate_state *s) {
    s->bitbuf = 0;
    s->bitcnt = 0;

    if (s->incnt + 4 > s->inlen) return -1;
    unsigned len = s->in[s->incnt] | ((unsigned)s->in[s->incnt + 1] << 8);
    unsigned nlen = s->in[s->incnt + 2] | ((unsigned)s->in[s->incnt + 3] << 8);
    if (nlen != (~len & 0xFFFF)) return -1;      /* complement must match */
    s->incnt += 4;

    if (s->incnt + len > s->inlen) return -1;
    if (s->outcnt + len > s->outlen) return 1;

    for (unsigned i = 0; i < len; i++)
        s->out[s->outcnt++] = s->in[s->incnt++];

    return 0;
}

static int fixed_block(struct inflate_state *s) {
    static short lencnt[MAXBITS + 1], lensym[FIXLCODES];
    static short distcnt[MAXBITS + 1], distsym[MAXDCODES];
    static struct huffman lencode, distcode;
    static int built;

    if (!built) {
        short lengths[FIXLCODES];
        int symbol;
        for (symbol = 0;   symbol < 144; symbol++) lengths[symbol] = 8;
        for (;             symbol < 256; symbol++) lengths[symbol] = 9;
        for (;             symbol < 280; symbol++) lengths[symbol] = 7;
        for (;             symbol < FIXLCODES; symbol++) lengths[symbol] = 8;
        lencode.count = lencnt; lencode.symbol = lensym;
        construct(&lencode, lengths, FIXLCODES);

        for (symbol = 0; symbol < MAXDCODES; symbol++) lengths[symbol] = 5;
        distcode.count = distcnt; distcode.symbol = distsym;
        construct(&distcode, lengths, MAXDCODES);

        built = 1;
    }
    return codes(s, &lencode, &distcode);
}

static int dynamic_block(struct inflate_state *s) {
    static const short order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

    short lengths[MAXCODES];
    short lencnt[MAXBITS + 1], lensym[MAXLCODES];
    short distcnt[MAXBITS + 1], distsym[MAXDCODES];
    struct huffman lencode, distcode;

    lencode.count = lencnt;   lencode.symbol = lensym;
    distcode.count = distcnt; distcode.symbol = distsym;

    int nlen  = bits(s, 5); if (nlen  < 0) return -1; nlen  += 257;
    int ndist = bits(s, 5); if (ndist < 0) return -1; ndist += 1;
    int ncode = bits(s, 4); if (ncode < 0) return -1; ncode += 4;
    if (nlen > MAXLCODES || ndist > MAXDCODES) return -1;

    int index;
    for (index = 0; index < ncode; index++) {
        int v = bits(s, 3);
        if (v < 0) return -1;
        lengths[order[index]] = (short)v;
    }
    for (; index < 19; index++) lengths[order[index]] = 0;

    int err = construct(&lencode, lengths, 19);
    if (err != 0) return -1;                     /* must be complete */

    index = 0;
    while (index < nlen + ndist) {
        int symbol = decode(s, &lencode);
        if (symbol < 0) return symbol;

        if (symbol < 16) {
            lengths[index++] = (short)symbol;
            continue;
        }

        int len = 0;
        if (symbol == 16) {
            if (index == 0) return -1;
            len = lengths[index - 1];
            symbol = bits(s, 2); if (symbol < 0) return -1;
            symbol += 3;
        } else if (symbol == 17) {
            symbol = bits(s, 3); if (symbol < 0) return -1;
            symbol += 3;
        } else {
            symbol = bits(s, 7); if (symbol < 0) return -1;
            symbol += 11;
        }
        if (index + symbol > nlen + ndist) return -1;
        while (symbol--) lengths[index++] = (short)len;
    }

    if (lengths[256] == 0) return -1;            /* no end-of-block code */

    err = construct(&lencode, lengths, nlen);
    if (err && (err < 0 || nlen != lencode.count[0] + lencode.count[1]))
        return -1;

    err = construct(&distcode, lengths + nlen, ndist);
    if (err && (err < 0 || ndist != distcode.count[0] + distcode.count[1]))
        return -1;

    return codes(s, &lencode, &distcode);
}

/* Returns 0 on success, non-zero on failure. On success *out_size is set to
   the number of bytes produced. */
int psx_raw_inflate(void *out, unsigned long *out_size,
                    const void *in, unsigned long in_size) {
    struct inflate_state s;

    s.in = (const u8 *)in;
    s.inlen = in_size;
    s.incnt = 0;
    s.bitbuf = 0;
    s.bitcnt = 0;
    s.out = (u8 *)out;
    s.outlen = *out_size;
    s.outcnt = 0;

    int last, err;
    do {
        last = bits(&s, 1);
        if (last < 0) { err = -1; break; }
        int type = bits(&s, 2);
        if (type < 0) { err = -1; break; }

        err = (type == 0) ? stored(&s)
            : (type == 1) ? fixed_block(&s)
            : (type == 2) ? dynamic_block(&s)
            : -1;
        if (err != 0) break;
    } while (!last);

    *out_size = s.outcnt;
    return err;
}
