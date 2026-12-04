/* C4 launch-transition kernels. See fx_simd.h. SPDX: original. */
#include "fx_simd.h"
#include "space_r2.h"
#if defined(__SSE2__)
#include <emmintrin.h>
#define FX_SSE2 1
#else
#define FX_SSE2 0
#endif

void fx_cols_spot(u16 *w1, int w, int cx, int half, int ramp, int depth, int scale, int *x0, int *x1)
{
    if (ramp < 1) ramp = 1;
    if (depth < 0) depth = 0;
    if (depth > 256) depth = 256;
    if (scale < 0) scale = 0;
    if (scale > 256) scale = 256;
    int b0 = w, b1 = 0;
    for (int x = 0; x < w; x++) {
        int d = x < cx - half ? (cx - half) - x : x > cx + half ? x - (cx + half) : 0;
        int r = d >= ramp ? 256 : d * 256 / ramp;
        int k = 256 - ((depth * r) >> 8);
        k = (k * scale) >> 8;
        if (k == 256) { if (x < b0) b0 = x; b1 = x + 1; }
        w1[x] = (u16)k;
    }
    if (b1 <= b0) { b0 = 0; b1 = 0; }
    if (x0) *x0 = b0;
    if (x1) *x1 = b1;
}

static inline u32 px_scale(u32 p, u32 k) {
    u32 b = (p & 0xFFu) * k >> 8, g = ((p >> 8) & 0xFFu) * k >> 8, r = ((p >> 16) & 0xFFu) * k >> 8;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}
LP_R2_STRIP
static inline u32 px_mix(u32 a, u32 b, u32 ka, u32 kb) {
    u32 cb = ((a & 0xFFu) * ka + (b & 0xFFu) * kb) >> 8;
    u32 cg = (((a >> 8) & 0xFFu) * ka + ((b >> 8) & 0xFFu) * kb) >> 8;
    u32 cr = (((a >> 16) & 0xFFu) * ka + ((b >> 16) & 0xFFu) * kb) >> 8;
    return 0xFF000000u | (cr << 16) | (cg << 8) | cb;
}

LP_R2_STRIP
void fx_ref_copy_cols(u32 *dst, const u32 *src, int w, int h, int pitch, const u16 *w1, int x0, int x1)
{
    for (int y = 0; y < h; y++) {
        u32 *d = dst + (long)y * pitch; const u32 *s = src + (long)y * pitch;
        for (int x = 0; x < w; x++) d[x] = (x >= x0 && x < x1) ? s[x] : px_scale(s[x], w1[x]);
    }
}
LP_R2_STRIP
void fx_ref_mix_cols(u32 *dst, const u32 *a, const u32 *b, int w, int h, int pitch, const u16 *wa1, int wb)
{
    for (int y = 0; y < h; y++) {
        u32 *d = dst + (long)y * pitch; const u32 *pa = a + (long)y * pitch, *pb = b + (long)y * pitch;
        for (int x = 0; x < w; x++) d[x] = px_mix(pa[x], pb[x], wa1[x], (u32)wb);
    }
}

#if FX_SSE2
static const u32 k_alpha[4] __attribute__((aligned(16))) = { 0xFF000000u, 0xFF000000u, 0xFF000000u, 0xFF000000u };
/* 4 column weights -> [k0 x4, k1 x4] and [k2 x4, k3 x4] (16-bit lanes, one per channel) */
static inline void expand_w(const u16 *w, __m128i *lo, __m128i *hi) {
    __m128i v = _mm_loadl_epi64((const __m128i *)w);           /* k0 k1 k2 k3 */
    __m128i d = _mm_unpacklo_epi16(v, v);                       /* k0 k0 k1 k1 k2 k2 k3 k3 */
    *lo = _mm_unpacklo_epi32(d, d);                             /* k0 k0 k0 k0 k1 k1 k1 k1 */
    *hi = _mm_unpackhi_epi32(d, d);                             /* k2 k2 k2 k2 k3 k3 k3 k3 */
}
/* scale span [xs, xe) of one row; xs, xe multiples of 4 for the vector part */
static void row_scale(u32 *d, const u32 *s, const u16 *w1, int xs, int xe) {
    const __m128i z = _mm_setzero_si128(), am = _mm_load_si128((const __m128i *)k_alpha);
    int x = xs;
    for (; x + 4 <= xe; x += 4) {
        __m128i p  = _mm_loadu_si128((const __m128i *)(s + x));
        __m128i wl, wh; expand_w(w1 + x, &wl, &wh);
        __m128i lo = _mm_srli_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(p, z), wl), 8);
        __m128i hi = _mm_srli_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(p, z), wh), 8);
        _mm_storeu_si128((__m128i *)(d + x), _mm_or_si128(_mm_packus_epi16(lo, hi), am));
    }
    for (; x < xe; x++) d[x] = px_scale(s[x], w1[x]);
}
static void row_copy(u32 *d, const u32 *s, int xs, int xe) {
    int x = xs;
    for (; x + 4 <= xe; x += 4) _mm_storeu_si128((__m128i *)(d + x), _mm_loadu_si128((const __m128i *)(s + x)));
    for (; x < xe; x++) d[x] = s[x];
}
#endif

LP_R2_STRIP
void fx_copy_cols(u32 *dst, const u32 *src, int w, int h, int pitch, const u16 *w1, int x0, int x1)
{
#if FX_SSE2
    if (x0 < 0) x0 = 0;
    if (x1 > w) x1 = w;
    if (x1 < x0) x1 = x0;
    for (int y = 0; y < h; y++) {
        u32 *d = dst + (long)y * pitch; const u32 *s = src + (long)y * pitch;
        row_scale(d, s, w1, 0, x0);
        row_copy(d, s, x0, x1);
        row_scale(d, s, w1, x1, w);
    }
#else
    fx_ref_copy_cols(dst, src, w, h, pitch, w1, x0, x1);
#endif
}

LP_R2_STRIP
void fx_mix_cols(u32 *dst, const u32 *a, const u32 *b, int w, int h, int pitch, const u16 *wa1, int wb)
{
#if FX_SSE2
    if (wb < 0) wb = 0;
    if (wb > 256) wb = 256;
    const __m128i z = _mm_setzero_si128(), am = _mm_load_si128((const __m128i *)k_alpha), vb = _mm_set1_epi16((short)wb);
    for (int y = 0; y < h; y++) {
        u32 *d = dst + (long)y * pitch; const u32 *pa = a + (long)y * pitch, *pb = b + (long)y * pitch;
        int x = 0;
        for (; x + 4 <= w; x += 4) {
            __m128i va = _mm_loadu_si128((const __m128i *)(pa + x)), vv = _mm_loadu_si128((const __m128i *)(pb + x));
            __m128i wl, wh; expand_w(wa1 + x, &wl, &wh);
            __m128i lo = _mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(va, z), wl), _mm_mullo_epi16(_mm_unpacklo_epi8(vv, z), vb));
            __m128i hi = _mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(va, z), wh), _mm_mullo_epi16(_mm_unpackhi_epi8(vv, z), vb));
            lo = _mm_srli_epi16(lo, 8); hi = _mm_srli_epi16(hi, 8);
            _mm_storeu_si128((__m128i *)(d + x), _mm_or_si128(_mm_packus_epi16(lo, hi), am));
        }
        for (; x < w; x++) d[x] = px_mix(pa[x], pb[x], wa1[x], (u32)wb);
    }
#else
    fx_ref_mix_cols(dst, a, b, w, h, pitch, wa1, wb);
#endif
}

/* ===================================================================== C4R2 */
int fx_light_row(const fx_light_t *L, int y) {
    if (!L || !L->on || L->gain <= 0 || L->tail < 1 || L->lead < 1) return 0;
    int d = y - L->head_y, s;
    if (d <= 0) { if (-d >= L->tail) return 0; s = 256 - (-d * 256) / L->tail; s = (s * s) >> 8; }                     /* tail: rises toward the head */
    else        { if (d >= L->lead) return 0; s = 256 - (d * 256) / L->lead; s = (s * s * (768 - 2 * s)) >> 16; }     /* head: smooth short fall */
    return (s * L->gain) >> 8;
}
static inline u32 px_lit(u32 p, u32 w, u32 base, const u32 g[6]) {
    u32 o = 0xFF000000u, wb = w > base ? w - base : 0;
    for (int c = 0; c < 3; c++) {
        u32 W = w + (((wb << 8) * g[c]) >> 16), v = ((((p >> (8 * c)) & 0xFFu) * W) >> 8) + (((wb << 8) * g[3 + c]) >> 16);
        o |= (v > 255 ? 255 : v) << (8 * c);
    }
    return o;
}
/* g[0..2] multiplicative gain per channel (B, G, R), g[3..5] additive light per channel, pre-divided by the
   spotlight depth so the open centre (w - base = depth) receives exactly add_c x gy / 256 */
static void lit_gains(const fx_light_t *L, int gy, u32 g[6]) {
    u32 depth = (u32)(256 - L->base); if (depth < 1) depth = 1;
    g[0] = (u32)(gy * L->tint_b) >> 8; g[1] = (u32)(gy * L->tint_g) >> 8; g[2] = (u32)(gy * L->tint_r) >> 8;
    g[3] = ((u32)gy * (u32)L->add_b) / depth; g[4] = ((u32)gy * (u32)L->add_g) / depth; g[5] = ((u32)gy * (u32)L->add_r) / depth;
    for (int i = 3; i < 6; i++) if (g[i] > 65535u) g[i] = 65535u;
}
static void lit_span(const fx_light_t *L, int w, int x0, int x1, int *lx0, int *lx1) {
    int a = L->lx0 < 0 ? 0 : L->lx0, b = L->lx1 > w ? w : L->lx1;
    if (a > x0) a = x0;
    if (b < x1) b = x1;
    *lx0 = a; *lx1 = b;
}
LP_R2_STRIP
void fx_ref_copy_spot(u32 *dst, const u32 *src, int w, int h, int pitch, const u16 *w1, int x0, int x1, const fx_light_t *L) {
    if (x0 < 0) x0 = 0;
    if (x1 > w) x1 = w;
    if (x1 < x0) x1 = x0;
    for (int y = 0; y < h; y++) {
        u32 *d = dst + (long)y * pitch; const u32 *s = src + (long)y * pitch;
        int gy = fx_light_row(L, y), lx0 = w, lx1 = w; u32 g[6] = { 0, 0, 0, 0, 0, 0 };
        if (gy) { lit_gains(L, gy, g); lit_span(L, w, x0, x1, &lx0, &lx1); }
        for (int x = 0; x < w; x++) {
            if (gy && x >= lx0 && x < lx1) d[x] = px_lit(s[x], w1[x], (u32)L->base, g);
            else d[x] = (x >= x0 && x < x1) ? s[x] : px_scale(s[x], w1[x]);
        }
    }
}
static inline u32 px_mixrow(u32 a, u32 b, u32 W, u32 rb) {
    u32 o = 0xFF000000u;
    for (int c = 0; c < 3; c++) {
        u32 v = ((((a >> (8 * c)) & 0xFFu) * W) >> 8) + ((((b >> (8 * c)) & 0xFFu) * rb) >> 8);
        o |= (v > 255 ? 255 : v) << (8 * c);
    }
    return o;
}
void fx_ref_mix_row(u32 *dst, const u32 *a, const u32 *b, int w, const u16 *wa1, int ra, int rb) {
    if (rb < 0) rb = 0;
    if (rb > 512) rb = 512;
    if (ra <= 0 && rb == 256) { for (int x = 0; x < w; x++) dst[x] = b[x]; return; }   /* the splash as it is (same as the SSE2 path) */
    for (int x = 0; x < w; x++) {
        u32 W = ra >= 256 ? wa1[x] : ra <= 0 ? 0 : ((u32)wa1[x] * (u32)ra) >> 8;
        dst[x] = px_mixrow(a[x], b[x], W, (u32)rb);
    }
}
void fx_reveal_row(int y, int h, int p_q8, int feather, int glow_h, int glow_q8, int *ra, int *rb) {
    if (p_q8 <= 0) { *ra = 256; *rb = 0; return; }
    if (p_q8 >= 256) { *ra = 0; *rb = 256; return; }
    if (feather < 1) feather = 1;
    if (glow_h > feather) glow_h = feather;
    int front = (int)(((long)(h + feather) * p_q8) >> 8);                 /* 0: nothing revealed; H + feather: everything */
    int u = front - y, ar;                                          /* rows above the front are revealed */
    if (u <= 0) ar = 0; else if (u >= feather) ar = 256; else { int t = (u * 256) / feather; ar = (t * t * (768 - 2 * t)) >> 16; }
    int g = 0;
    if (glow_h > 0 && u > 0 && u < glow_h) { int t = (u * 256) / glow_h; g = (((t * (256 - t)) >> 6) * glow_q8) >> 8; }   /* 4t(1-t): a light line just above the front */
    *ra = ((256 - ar) * (256 - ar)) >> 8;                           /* the page dips out (the C3/C4R1 curve, now per row) */
    *rb = (ar * (256 + g)) >> 8;
}
#if FX_SSE2
static void row_lit(u32 *d, const u32 *s, const u16 *w1, int xs, int xe, u32 base, const u32 g[6]) {
    const __m128i z = _mm_setzero_si128(), am = _mm_load_si128((const __m128i *)k_alpha), bv = _mm_set1_epi16((short)base);
    const __m128i gv = _mm_setr_epi16((short)g[0], (short)g[1], (short)g[2], 0, (short)g[0], (short)g[1], (short)g[2], 0);
    const __m128i av = _mm_setr_epi16((short)g[3], (short)g[4], (short)g[5], 0, (short)g[3], (short)g[4], (short)g[5], 0);
    int x = xs;
    for (; x < xe && (x & 3); x++) d[x] = px_lit(s[x], w1[x], base, g);
    for (; x + 4 <= xe; x += 4) {
        __m128i p = _mm_loadu_si128((const __m128i *)(s + x)), wl, wh; expand_w(w1 + x, &wl, &wh);
        __m128i dl = _mm_slli_epi16(_mm_subs_epu16(wl, bv), 8), dh = _mm_slli_epi16(_mm_subs_epu16(wh, bv), 8);
        wl = _mm_add_epi16(wl, _mm_mulhi_epu16(dl, gv));
        wh = _mm_add_epi16(wh, _mm_mulhi_epu16(dh, gv));
        __m128i lo = _mm_add_epi16(_mm_mulhi_epu16(_mm_unpacklo_epi8(z, p), wl), _mm_mulhi_epu16(dl, av));
        __m128i hi = _mm_add_epi16(_mm_mulhi_epu16(_mm_unpackhi_epi8(z, p), wh), _mm_mulhi_epu16(dh, av));
        _mm_storeu_si128((__m128i *)(d + x), _mm_or_si128(_mm_packus_epi16(lo, hi), am));
    }
    for (; x < xe; x++) d[x] = px_lit(s[x], w1[x], base, g);
}
#endif
void fx_copy_spot(u32 *dst, const u32 *src, int w, int h, int pitch, const u16 *w1, int x0, int x1, const fx_light_t *L) {
#if FX_SSE2
    if (x0 < 0) x0 = 0;
    if (x1 > w) x1 = w;
    if (x1 < x0) x1 = x0;
    for (int y = 0; y < h; y++) {
        u32 *d = dst + (long)y * pitch; const u32 *s = src + (long)y * pitch;
        int gy = fx_light_row(L, y);
        if (!gy) { row_scale(d, s, w1, 0, x0); row_copy(d, s, x0, x1); row_scale(d, s, w1, x1, w); continue; }   /* the C4R1 path */
        u32 g[6]; lit_gains(L, gy, g);
        int lx0, lx1; lit_span(L, w, x0, x1, &lx0, &lx1);
        row_scale(d, s, w1, 0, lx0); row_lit(d, s, w1, lx0, lx1, (u32)L->base, g); row_scale(d, s, w1, lx1, w);
    }
#else
    fx_ref_copy_spot(dst, src, w, h, pitch, w1, x0, x1, L);
#endif
}
void fx_mix_row(u32 *dst, const u32 *a, const u32 *b, int w, const u16 *wa1, int ra, int rb) {
#if FX_SSE2
    if (rb < 0) rb = 0;
    if (rb > 512) rb = 512;
    if (ra <= 0 && rb == 256) { row_copy(dst, b, 0, w); return; }
    const __m128i z = _mm_setzero_si128(), am = _mm_load_si128((const __m128i *)k_alpha), vb = _mm_set1_epi16((short)rb);
    const __m128i va_s = _mm_set1_epi16((short)(ra > 0 && ra < 256 ? ra << 8 : 0));
    int x = 0;
    for (; x + 4 <= w; x += 4) {
        __m128i pb = _mm_loadu_si128((const __m128i *)(b + x));
        __m128i lo = _mm_mulhi_epu16(_mm_unpacklo_epi8(z, pb), vb), hi = _mm_mulhi_epu16(_mm_unpackhi_epi8(z, pb), vb);
        if (ra > 0) {
            __m128i pa = _mm_loadu_si128((const __m128i *)(a + x)), wl, wh; expand_w(wa1 + x, &wl, &wh);
            if (ra < 256) { wl = _mm_mulhi_epu16(wl, va_s); wh = _mm_mulhi_epu16(wh, va_s); }
            lo = _mm_add_epi16(lo, _mm_mulhi_epu16(_mm_unpacklo_epi8(z, pa), wl));
            hi = _mm_add_epi16(hi, _mm_mulhi_epu16(_mm_unpackhi_epi8(z, pa), wh));
        }
        _mm_storeu_si128((__m128i *)(dst + x), _mm_or_si128(_mm_packus_epi16(lo, hi), am));
    }
    if (x < w) fx_ref_mix_row(dst + x, a + x, b + x, w - x, wa1 + x, ra, rb);
#else
    fx_ref_mix_row(dst, a, b, w, wa1, ra, rb);
#endif
}

int fx_reveal_ease(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (t + ((t * t * (768 - 2 * t)) >> 16)) >> 1;
}
int fx_smoother_q8(int p) {
    if (p <= 0) return 0;
    if (p >= 256) return 256;
    long long t = p, v = t * t * t * (t * (t * 6 - 15 * 256) + 10 * 65536);
    return (int)(v >> 32);
}
void fx_sweep(fx_light_t *L, int pop_ms, int pop_total_ms, int end_y, int gain, int tail, int lead,
              int cx, int half, int ramp, int depth) {
    int t = (pop_total_ms <= 0 || pop_ms >= pop_total_ms) ? 256 : (pop_ms <= 0 ? 0 : pop_ms * 256 / pop_total_ms);
    int e = fx_smoother_q8(t), env = t < 52 ? t * 256 / 52 : t > 140 ? (256 - t) * 256 / 116 : 256;
    env = (env * env) >> 8;
    L->head_y = -lead + (((end_y + lead) * e) >> 8);
    L->tail = tail; L->lead = lead; L->gain = (gain * env) >> 8; L->on = L->gain > 0;
    L->tint_r = 222; L->tint_g = 206; L->tint_b = 256;                      /* cool, slightly violet light ... */
    L->add_r = 70; L->add_g = 62; L->add_b = 130;                           /* ... that also lifts the dark backdrop it passes */
    L->base = 256 - depth; L->lx0 = cx - half - ramp; L->lx1 = cx + half + ramp;
}
