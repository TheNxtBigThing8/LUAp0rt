/* LUAp0rt v1.0 frontend polish (Fable) -- the menu music with its piano accompaniment. PC tool; original work.
 *
 * THE EXISTING MUSIC IS KEPT. Its samples are read from the interface pack (music_ambient: the 24-second pad on
 * C - G - A minor - F, six seconds a chord) and used unchanged as the foundation, played four times: 96 seconds.
 * Over it a piano plays an original part that is different in each of the four passes, so it does not come round
 * every 24 seconds:
 *     pass 1   a memory surfacing     the pad alone at first; then single, unhurried notes
 *     pass 2   the theme              three notes rising through the chord, then settling by a step -- the same
 *                                     shape over each chord (G-C-E.. / B-D-G.. / C-E-A..), which is what makes it
 *                                     easy to remember; soft low notes under it
 *     pass 3   wonder                 the theme a little higher and fuller, touching the 7th and the 9th
 *     pass 4   quiet hope             long single notes, thinning out; the last bar is the pad alone
 * The piece is in 3/4 at 60 beats a minute (one beat a second, two bars to a chord): a slow waltz, like a lullaby.
 * The loop point falls in about six seconds without piano (the end of pass 4 and the start of pass 1).
 *
 * THE PIANO IS SYNTHESIZED HERE, from sine partials only (no samples, no recordings): slightly stretched partials as on
 * real strings, a soft felt-hammer spectrum that gets darker when played quietly, two strings a hair apart for warmth,
 * a quick first decay and a long aftersound, a held pedal that lifts just after each chord change, a narrow stereo
 * image, and a short, quiet room. Timing and touch vary slightly from note to note (from a fixed seed: the result is
 * the same every time). The piano sits in the octaves above the pad (which lives below 330 Hz), so they do not blur.
 *
 * LEVELS. The pad's samples are not rescaled. The piano is brought to a peak a little under the pad's, and the mix is
 * checked: its peak, and the peak at the default music volume (78 %) with the loudest UI sound on top.
 *
 *     fv1_music <interface pack> <outdir>
 * writes music_ambient.pcm (S16 stereo 48 kHz, for the pack), music_with_piano.wav and piano_only.wav (to listen to),
 * and prints a report. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR 48000
#define TWO_PI 6.283185307179586
#define PASSES 4
#define PIANO_PEAK 0.235            /* of full scale; the pad peaks at about 0.27 */

typedef struct { double t; int midi; double vel, hold; } ev_t;
/* time in seconds from the start (one beat = one second); MIDI note (60 = C4, 72 = C5, 84 = C6); touch 0..1;
   hold = 0: the pedal rule decides how long it rings */
static const ev_t SCORE[] = {
    /* ---- pass 1 (0 - 24): a memory surfacing ---- */
    { 3.0, 76, .30, 0 }, { 5.0, 79, .27, 0 },                                             /* C:  . . . | E . G */
    { 6.0, 74, .34, 0 }, { 9.0, 71, .28, 0 }, { 10.5, 74, .26, 0 },                       /* G:  D . . | B . D */
    { 12.0, 72, .34, 0 }, { 15.0, 76, .32, 0 }, { 16.5, 81, .28, 0 },                     /* Am: C . . | E . A */
    { 18.0, 77, .34, 0 }, { 20.0, 76, .28, 0 }, { 21.0, 72, .30, 0 },                     /* F:  F . E | C . . */
    { 23.0, 67, .28, 0 },                                                                 /*     pickup G */
    /* ---- pass 2 (24 - 48): the theme ---- */
    { 24.0, 72, .44, 0 }, { 25.0, 76, .46, 0 }, { 26.0, 79, .50, 0 }, { 27.0, 76, .42, 0 }, { 29.0, 74, .38, 0 },     /* C:  C E G | E . D */
    { 30.0, 71, .42, 0 }, { 31.0, 74, .44, 0 }, { 32.0, 79, .48, 0 }, { 33.0, 74, .40, 0 }, { 35.0, 71, .36, 0 },     /* G:  B D G | D . B */
    { 36.0, 72, .44, 0 }, { 37.0, 76, .46, 0 }, { 38.0, 81, .52, 0 }, { 39.0, 79, .44, 0 }, { 41.0, 76, .40, 0 },     /* Am: C E A | G . E */
    { 42.0, 77, .46, 0 }, { 43.5, 76, .38, 0 }, { 44.0, 72, .42, 0 }, { 45.0, 74, .40, 0 },                           /* F:  F .e C | D . . */
    { 24.0, 60, .24, 0 }, { 27.0, 60, .20, 0 }, { 30.0, 59, .24, 0 }, { 33.0, 62, .20, 0 },                           /* low notes */
    { 36.0, 57, .24, 0 }, { 39.0, 60, .20, 0 }, { 42.0, 57, .24, 0 }, { 45.0, 60, .20, 0 },
    /* ---- pass 3 (48 - 72): wonder ---- */
    { 48.0, 76, .44, 0 }, { 49.0, 79, .48, 0 }, { 50.0, 84, .54, 0 }, { 51.0, 83, .44, 0 }, { 53.0, 79, .40, 0 },     /* C:  E G C | B . G */
    { 54.0, 74, .44, 0 }, { 55.0, 79, .48, 0 }, { 56.0, 83, .52, 0 }, { 57.0, 81, .44, 0 }, { 59.0, 79, .40, 0 },     /* G:  D G B | A . G */
    { 60.0, 72, .44, 0 }, { 61.0, 76, .48, 0 }, { 62.0, 81, .52, 0 }, { 63.0, 84, .50, 0 }, { 64.5, 83, .40, 0 }, { 65.0, 81, .42, 0 },   /* Am: C E A | C .b A */
    { 66.0, 81, .48, 0 }, { 68.0, 79, .42, 0 }, { 69.0, 77, .44, 0 }, { 70.0, 76, .40, 0 }, { 71.0, 72, .42, 0 },     /* F:  A . G | F E C */
    { 48.0, 60, .24, 0 }, { 48.0, 67, .20, 0 }, { 51.0, 64, .20, 0 }, { 54.0, 59, .24, 0 }, { 54.0, 67, .20, 0 }, { 57.0, 62, .20, 0 },
    { 60.0, 57, .24, 0 }, { 60.0, 64, .20, 0 }, { 63.0, 60, .20, 0 }, { 66.0, 57, .24, 0 }, { 66.0, 65, .20, 0 }, { 69.0, 60, .20, 0 },
    /* ---- pass 4 (72 - 96): quiet hope ---- */
    { 72.0, 76, .42, 0 }, { 75.0, 72, .38, 0 },                                           /* C:  E . . | C . . */
    { 78.0, 74, .40, 0 }, { 81.0, 71, .36, 0 }, { 83.0, 74, .32, 0 },                     /* G:  D . . | B . D */
    { 84.0, 72, .40, 0 }, { 87.0, 69, .36, 0 },                                           /* Am: C . . | A . . */
    { 90.0, 72, .36, 2.6 }, { 92.0, 69, .32, 2.2 },                                       /* F:  C . A | . . .  (the last bar: the pad alone) */
    { 72.0, 60, .22, 0 }, { 78.0, 59, .22, 0 }, { 84.0, 57, .22, 0 }, { 90.0, 57, .20, 3.0 },
};
#define N_EV ((int)(sizeof SCORE / sizeof SCORE[0]))

static uint32_t g_seed = 0x5EED1234u;
static double rnd(void) { g_seed = g_seed * 1664525u + 1013904223u; return (double)(g_seed >> 8) / 16777216.0 * 2.0 - 1.0; }     /* -1 .. 1 */

/* one piano note into L/R (which are `n` frames long with room for the tail) */
static void piano_note(double *L, double *R, long n, double t0, int midi, double vel, double t_off)
{
    double f0 = 440.0 * pow(2.0, (midi - 69) / 12.0);
    double B = 0.00028 * pow(f0 / 261.63, 1.3);                           /* inharmonicity: partials a little sharp, more so higher up */
    int K = (int)(8500.0 / f0); if (K > 16) K = 16; if (K < 3) K = 3;
    double p = 1.55 + 1.5 * (1.0 - vel);                                  /* spectral slope: a soft touch is darker */
    double tau1 = 2.9 * pow(261.63 / f0, 0.45);                           /* the fundamental's decay: longer low down */
    double pan = (midi - 72) / 12.0 * 0.22; if (pan > 0.3) pan = 0.3; if (pan < -0.3) pan = -0.3;
    double gl = cos((pan + 1.0) * 0.25 * M_PI), gr = sin((pan + 1.0) * 0.25 * M_PI);
    long i0 = (long)(t0 * SR), i1 = (long)((t_off + 1.2) * SR); if (i1 > n) i1 = n;
    double amp = 0.55 * vel * vel + 0.45 * vel;                           /* touch -> loudness */
    for (int k = 1; k <= K; k++) {
        double fk = k * f0 * sqrt(1.0 + B * k * k);
        if (fk > 9000.0) break;
        double ak = fabs(sin(k * M_PI / 7.6)) / pow((double)k, p);      /* the hammer strikes about 1/8 along the string */
        double tk = tau1 / (1.0 + 0.32 * (k - 1));
        double det = fk * (pow(2.0, 0.55 / 1200.0) - 1.0);               /* two strings, 0.55 cents either side */
        double w1 = TWO_PI * (fk - det) / SR, w2 = TWO_PI * (fk + det) / SR, ph1 = rnd() * M_PI, ph2 = rnd() * M_PI;
        for (long i = i0; i < i1; i++) {
            double t = (double)(i - i0) / SR;
            double a = t < 0.007 ? 0.5 - 0.5 * cos(M_PI * t / 0.007) : 1.0;                       /* felt: a rounded 7 ms attack */
            double e = 0.72 * exp(-t / (0.38 * tk)) + 0.28 * exp(-t / (1.7 * tk));               /* quick first decay, long aftersound */
            double tr = (double)i / SR - t_off;                                                   /* the damper comes down softly */
            if (tr > 0) e *= exp(-tr / 0.22);
            double s = 0.5 * (sin(w1 * (i - i0) + ph1) + sin(w2 * (i - i0) + ph2));
            double v = s * a * e * ak * amp;
            L[i] += v * gl; R[i] += v * gr;
        }
    }
}

/* a short, quiet room: four damped combs and two all-passes a side (Schroeder), slightly different left and right */
static void room(double *x, long n, const int *comb, const int *ap, double fb, double damp, double wet)
{
    double *y = calloc((size_t)n, sizeof(double));
    for (int c = 0; c < 4; c++) {
        int d = comb[c]; double *buf = calloc((size_t)d, sizeof(double)), lp = 0; int w = 0;
        for (long i = 0; i < n; i++) { double o = buf[w]; lp = o * (1.0 - damp) + lp * damp; buf[w] = x[i] + lp * fb; if (++w == d) w = 0; y[i] += o * 0.25; }
        free(buf);
    }
    for (int a = 0; a < 2; a++) {
        int d = ap[a]; double *buf = calloc((size_t)d, sizeof(double)); int w = 0;
        for (long i = 0; i < n; i++) { double b = buf[w], in = y[i]; double o = -0.5 * in + b; buf[w] = in + 0.5 * o; if (++w == d) w = 0; y[i] = o; }
        free(buf);
    }
    for (long i = 0; i < n; i++) x[i] += wet * y[i];
    free(y);
}

static void put16(FILE *f, int v) { fputc(v & 255, f); fputc((v >> 8) & 255, f); }
static void put32(FILE *f, uint32_t v) { put16(f, (int)(v & 65535)); put16(f, (int)(v >> 16)); }
static void wav(const char *path, const int16_t *s, long frames)
{
    FILE *w = fopen(path, "wb"); if (!w) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    fwrite("RIFF", 1, 4, w); put32(w, 36u + (uint32_t)frames * 4u); fwrite("WAVEfmt ", 1, 8, w); put32(w, 16); put16(w, 1); put16(w, 2);
    put32(w, SR); put32(w, SR * 4); put16(w, 4); put16(w, 16); fwrite("data", 1, 4, w); put32(w, (uint32_t)frames * 4u);
    fwrite(s, 4, (size_t)frames, w); fclose(w);
}
static double db(double x) { return x > 0 ? 20.0 * log10(x) : -200.0; }

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: fv1_music <interface pack> <outdir>\n"); return 2; }
    /* ---- the existing music, from the pack ---- */
    FILE *f = fopen(argv[1], "rb"); if (!f) { fprintf(stderr, "cannot read %s\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END); long size = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *pk = malloc((size_t)size); if (fread(pk, 1, (size_t)size, f) != (size_t)size) return 1; fclose(f);
    uint32_t count; memcpy(&count, pk + 8, 4);
    const int16_t *pad = 0; long pad_n = 0;
    for (uint32_t i = 0; i < count; i++) {
        const unsigned char *e = pk + 16 + 48 * i; uint32_t typ, off, sz; memcpy(&typ, e + 16, 4); memcpy(&off, e + 28, 4); memcpy(&sz, e + 32, 4);
        if (typ == 4 && !strncmp((const char *)e, "music_ambient", 16)) { pad = (const int16_t *)(pk + off); pad_n = sz / 4; }
    }
    if (!pad || pad_n != 24 * SR) { fprintf(stderr, "the pack's music is not the 24-second track this part was written for (%ld frames)\n", pad_n); return 1; }
    long N = pad_n * PASSES, TAIL = 6L * SR, M = N + TAIL;
    /* ---- the piano ---- */
    double *L = calloc((size_t)M, sizeof(double)), *R = calloc((size_t)M, sizeof(double));
    double first = 1e9, last = 0; int lo = 127, hi = 0;
    for (int k = 0; k < N_EV; k++) {
        const ev_t *e = &SCORE[k];
        double t = e->t + rnd() * 0.012 + 0.012, v = e->vel * (1.0 + rnd() * 0.06);                /* a human hand: +-12 ms, +-6 % */
        double bound = (floor(e->t / 6.0) + 1.0) * 6.0;                                            /* the next chord change */
        double off = bound + 0.25;                                                                 /* the pedal lifts just after it */
        if (bound - e->t < 1.2) off = e->t + 2.2;                                                  /* a pickup note rings on into the new chord */
        if (off < e->t + 2.5) off = e->t + 2.5;
        if (e->hold > 0) off = e->t + e->hold;
        piano_note(L, R, M, t, e->midi, v, off);
        if (e->t < first) first = e->t; if (off > last) last = off; if (e->midi < lo) lo = e->midi; if (e->midi > hi) hi = e->midi;
    }
    /* soft top (felt), the room, then the tail past the end folded onto the start so the loop is seamless */
    { double a = 1.0 - exp(-TWO_PI * 5200.0 / SR), yl = 0, yr = 0; for (long i = 0; i < M; i++) { yl += a * (L[i] - yl); yr += a * (R[i] - yr); L[i] = yl; R[i] = yr; } }
    { static const int cl[4] = { 1687, 1601, 2053, 2251 }, cr[4] = { 1733, 1637, 2011, 2203 }, al[2] = { 389, 127 }, ar[2] = { 401, 139 };
      room(L, M, cl, al, 0.80, 0.35, 0.16); room(R, M, cr, ar, 0.80, 0.35, 0.16); }
    double tail_pk = 0;
    for (long i = N; i < M; i++) { L[i - N] += L[i]; R[i - N] += R[i]; if (fabs(L[i]) > tail_pk) tail_pk = fabs(L[i]); }
    double pp = 0; for (long i = 0; i < N; i++) { if (fabs(L[i]) > pp) pp = fabs(L[i]); if (fabs(R[i]) > pp) pp = fabs(R[i]); }
    double g = PIANO_PEAK / pp;
    /* ---- mix: the pad's own samples + the piano ---- */
    int16_t *mix = malloc((size_t)N * 4), *solo = malloc((size_t)N * 4);
    double e_pad = 0, e_pno = 0, e_mix = 0, pk_pad = 0, pk_mix = 0; long act = 0, clip = 0, quiet = 0;
    for (long i = 0; i < N; i++) {
        const int16_t *p = pad + (i % pad_n) * 2;
        double pl = L[i] * g * 32767.0, pr = R[i] * g * 32767.0;
        long ml = lrint(p[0] + pl), mr = lrint(p[1] + pr);
        if (ml > 32767 || ml < -32768 || mr > 32767 || mr < -32768) clip++;
        if (ml > 32767) ml = 32767; if (ml < -32768) ml = -32768; if (mr > 32767) mr = 32767; if (mr < -32768) mr = -32768;
        mix[i * 2] = (int16_t)ml; mix[i * 2 + 1] = (int16_t)mr; solo[i * 2] = (int16_t)lrint(pl); solo[i * 2 + 1] = (int16_t)lrint(pr);
        double xp = (p[0] + p[1]) / 65534.0, xn = (pl + pr) / 65534.0, xm = (ml + mr) / 65534.0;
        e_pad += xp * xp; e_mix += xm * xm; if (fabs(xn) > 0.0008) { e_pno += xn * xn; act++; } else quiet++;
        if (fabs(p[0] / 32767.0) > pk_pad) pk_pad = fabs(p[0] / 32767.0); if (fabs(p[1] / 32767.0) > pk_pad) pk_pad = fabs(p[1] / 32767.0);
        if (labs(ml) / 32767.0 > pk_mix) pk_mix = labs(ml) / 32767.0; if (labs(mr) / 32767.0 > pk_mix) pk_mix = labs(mr) / 32767.0;
    }
    /* the loop seam: the step from the last frame to the first, against the largest step anywhere in the piece */
    long seam = labs((long)mix[0] - mix[(N - 1) * 2]), big = 0;
    for (long i = 1; i < N; i++) { long d = labs((long)mix[i * 2] - mix[(i - 1) * 2]); if (d > big) big = d; }
    /* the pad is in the mix unchanged wherever the piano is silent */
    long same = 0, silent = 0;
    for (long i = 0; i < N; i++) if (solo[i * 2] == 0 && solo[i * 2 + 1] == 0) { silent++; const int16_t *p = pad + (i % pad_n) * 2; if (mix[i * 2] == p[0] && mix[i * 2 + 1] == p[1]) same++; }
    char path[700];
    snprintf(path, sizeof path, "%s/music_ambient.pcm", argv[2]); f = fopen(path, "wb"); if (!f) return 1; fwrite(mix, 4, (size_t)N, f); fclose(f);
    snprintf(path, sizeof path, "%s/music_with_piano.wav", argv[2]); wav(path, mix, N);
    snprintf(path, sizeof path, "%s/piano_only.wav", argv[2]); wav(path, solo, N);
    double r_pad = sqrt(e_pad / N), r_pno = sqrt(e_pno / (act ? act : 1)), r_mix = sqrt(e_mix / N);
    double at78 = pk_mix * 200.0 / 256.0, with_sfx = at78 + 0.36 * 90.0 / 256.0;
    printf("music: the pack's 24.0 s track x %d = %.1f s (%ld frames, %ld bytes); piano: %d notes, MIDI %d..%d (%.0f..%.0f Hz), first at %.1f s, last damped at %.1f s\n",
           PASSES, (double)N / SR, N, N * 4, N_EV, lo, hi, 440.0 * pow(2.0, (lo - 69) / 12.0), 440.0 * pow(2.0, (hi - 69) / 12.0), first, last);
    printf("levels (of full scale): pad peak %.3f (%.1f dB), rms %.4f (%.1f dB); piano peak %.3f (%.1f dB), rms while sounding %.4f (%.1f dB) = %+.1f dB against the pad\n",
           pk_pad, db(pk_pad), r_pad, db(r_pad), PIANO_PEAK, db(PIANO_PEAK), r_pno, db(r_pno), db(r_pno) - db(r_pad));
    printf("mix: peak %.3f (%.1f dB), rms %.4f (%.1f dB, %+.1f dB against the pad alone); frames that needed clipping %ld\n", pk_mix, db(pk_mix), r_mix, db(r_mix), db(r_mix) - db(r_pad), clip);
    printf("at the default music volume (78 %%): peak %.3f; with the loudest UI sound at 35 %% on top: %.3f of full scale\n", at78, with_sfx);
    printf("the piano is silent for %.0f %% of the piece (%.1f s); in those frames the mix is the pad's own samples: %ld of %ld identical\n",
           100.0 * quiet / N, (double)quiet / SR, same, silent);
    printf("loop: the tail past the end (peak %.5f) is folded onto the start; step across the loop point %ld (largest step inside the piece %ld)\n", tail_pk * g, seam, big);
    int ok = clip == 0 && pk_mix < 0.62 && with_sfx < 0.75 && same == silent && seam <= big && db(r_pno) - db(r_pad) < 2.0 && db(r_pno) - db(r_pad) > -9.0;
    printf("FV1 MUSIC: %s\n", ok ? "PASS (levels, loop and foundation checked; the music itself is to be judged by ear)" : "FAIL");
    return ok ? 0 : 1;
}
