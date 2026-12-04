/* LUAp0rt v1.0 frontend polish (Fable) -- the UI sound family. PC tool; original work, synthesized here from nothing
 * but sine waves: no samples, no recordings, no noise.
 *
 * One voice for every sound, so they are heard as a family: a soft, rounded, bell-like tone (a sine with a little
 * second and third harmonic that die away quickly, a 5 ms rounded attack, an exponential decay). The notes come from the
 * key of LUAp0rt's menu music (C major: C, E, G), so a sound never clashes with the music under it.
 *
 *   sfx_tick     moving between games / rows       one very short, quiet G5 with a soft "felt" transient
 *   sfx_whoosh   jumping through the library       two quick notes rising, G5 -> C6   (replaces the noise sweep; the
 *                (L2 / R2)                          pack name is kept so every frontend build gets the new sound)
 *   sfx_confirm  confirming, opening a menu        two notes rising, E5 -> G5
 *   sfx_back     going back, closing a menu        two notes falling, E5 -> C5
 *   sfx_toggle   switching an option on / off      one short C5 that dips a semitone
 *   sfx_enter    entering a system's library       C5 E5 G5 C6 opening upward over a soft held fifth: a welcome
 *   sfx_home     returning to the dashboard        G5 E5 C5 settling back down
 *   sfx_exit     leaving LUAp0rt                    C6 G5 E5 C5, slower, with a low C: a quiet goodbye
 *
 * Each sound is brought to its own peak level (quiet for what is heard hundreds of times, a little fuller for the rare
 * transitions), low-passed at 7 kHz, and ends on silence (no click).
 *
 *     fv1_sfx <outdir>      writes <name>.wav (to listen to) and <name>.pcm (S16 stereo 48 kHz, for the pack), and a report
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR 48000
#define TWO_PI 6.283185307179586
typedef struct { double t0, f, amp, tau, pan, h2, h3, glide_semi, glide_s, attack; } note_t;

static void add_note(double *L, double *R, int n, const note_t *q)
{
    int i0 = (int)(q->t0 * SR);
    double gl = cos((q->pan + 1.0) * 0.25 * M_PI), gr = sin((q->pan + 1.0) * 0.25 * M_PI), ph = 0.0;
    double att = q->attack > 0 ? q->attack : 0.005;
    for (int i = i0; i < n; i++) {
        double t = (double)(i - i0) / SR;
        double f = q->f;
        if (q->glide_s > 0) { double k = t < q->glide_s ? t / q->glide_s : 1.0; f *= pow(2.0, q->glide_semi * k / 12.0); }
        ph += TWO_PI * f / SR;
        double a = t < att ? 0.5 - 0.5 * cos(M_PI * t / att) : 1.0;            /* rounded attack: no click */
        double e = a * exp(-t / q->tau);
        double s = sin(ph) + q->h2 * sin(2.0 * ph) * exp(-t / (q->tau * 0.5)) + q->h3 * sin(3.0 * ph) * exp(-t / (q->tau * 0.33));
        L[i] += s * e * q->amp * gl; R[i] += s * e * q->amp * gr;
    }
}

typedef struct { const char *name; double seconds, peak; int n; note_t notes[10]; const char *what; } sound_t;
#define C4 261.626
#define C5 523.251
#define E5 659.255
#define G5 783.991
#define C6 1046.502
#define C7 2093.005
/*            t0     f    amp   tau    pan   h2    h3   glide      attack */
static const sound_t SOUNDS[] = {
    { "sfx_tick", 0.075, 0.26, 2, { { 0.000, G5, 1.00, 0.016, 0.0, 0.20, 0.05, 0, 0, 0.003 },
                                    { 0.000, C7, 0.22, 0.003, 0.0, 0.00, 0.00, 0, 0, 0.001 } }, "moving between games and rows" },
    { "sfx_whoosh", 0.26, 0.30, 2, { { 0.000, G5, 0.90, 0.045, -0.15, 0.18, 0.05 },
                                     { 0.055, C6, 1.00, 0.055, 0.15, 0.16, 0.04 } }, "jumping through the library (L2 / R2)" },
    { "sfx_confirm", 0.38, 0.32, 2, { { 0.000, E5, 0.88, 0.070, -0.10, 0.20, 0.06 },
                                      { 0.075, G5, 1.00, 0.100, 0.10, 0.18, 0.05 } }, "confirming; opening a menu" },
    { "sfx_back", 0.38, 0.30, 2, { { 0.000, E5, 0.92, 0.060, 0.10, 0.20, 0.06 },
                                   { 0.075, C5, 1.00, 0.100, -0.10, 0.20, 0.06 } }, "going back; closing a menu" },
    { "sfx_toggle", 0.10, 0.28, 2, { { 0.000, C5 * 1.0594631, 1.00, 0.028, 0.0, 0.22, 0.06, -1.0, 0.030, 0.003 },
                                     { 0.000, C7, 0.16, 0.003, 0.0, 0.00, 0.00, 0, 0, 0.001 } }, "switching an option on or off" },
    { "sfx_enter", 0.95, 0.36, 6, { { 0.000, C5, 0.80, 0.25, -0.30, 0.18, 0.05 }, { 0.065, E5, 0.82, 0.25, -0.10, 0.18, 0.05 },
                                    { 0.130, G5, 0.90, 0.28, 0.10, 0.16, 0.04 }, { 0.195, C6, 1.00, 0.32, 0.30, 0.14, 0.03 },
                                    { 0.100, C5, 0.22, 0.30, -0.40, 0.0, 0.0, 0, 0, 0.12 }, { 0.100, G5, 0.20, 0.30, 0.40, 0.0, 0.0, 0, 0, 0.12 } },
      "entering a system's library" },
    { "sfx_home", 0.62, 0.32, 3, { { 0.000, G5, 0.92, 0.18, 0.20, 0.18, 0.05 }, { 0.070, E5, 0.90, 0.18, 0.00, 0.18, 0.05 },
                                   { 0.140, C5, 1.00, 0.24, -0.20, 0.20, 0.05 } }, "returning to the dashboard" },
    { "sfx_exit", 1.15, 0.32, 5, { { 0.000, C6, 0.90, 0.35, 0.25, 0.14, 0.03 }, { 0.120, G5, 0.90, 0.35, 0.08, 0.16, 0.04 },
                                   { 0.240, E5, 0.92, 0.35, -0.08, 0.18, 0.05 }, { 0.360, C5, 1.00, 0.40, -0.25, 0.20, 0.05 },
                                   { 0.360, C4, 0.40, 0.45, 0.0, 0.10, 0.0, 0, 0, 0.03 } }, "leaving LUAp0rt" },
};

static void put16(FILE *f, int v) { fputc(v & 255, f); fputc((v >> 8) & 255, f); }
static void put32(FILE *f, uint32_t v) { put16(f, (int)(v & 65535)); put16(f, (int)(v >> 16)); }

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: fv1_sfx <outdir>\n"); return 2; }
    printf("%-12s %7s %6s %6s %7s %8s %9s  %s\n", "sound", "frames", "ms", "peak", "rms", ">4 kHz", "last 2ms", "used for");
    for (size_t k = 0; k < sizeof SOUNDS / sizeof SOUNDS[0]; k++) {
        const sound_t *s = &SOUNDS[k]; int n = (int)(s->seconds * SR);
        double *L = calloc((size_t)n, sizeof(double)), *R = calloc((size_t)n, sizeof(double));
        for (int j = 0; j < s->n; j++) add_note(L, R, n, &s->notes[j]);
        /* one-pole low-pass at 7 kHz (softness), then the last 8 ms eased to silence */
        double a = 1.0 - exp(-TWO_PI * 7000.0 / SR), yl = 0, yr = 0, pk = 0;
        for (int i = 0; i < n; i++) { yl += a * (L[i] - yl); yr += a * (R[i] - yr); L[i] = yl; R[i] = yr; }
        int tail = (int)(0.008 * SR);
        for (int i = 0; i < tail; i++) { double g = 0.5 + 0.5 * cos(M_PI * (double)i / tail); L[n - tail + i] *= g; R[n - tail + i] *= g; }
        for (int i = 0; i < n; i++) { if (fabs(L[i]) > pk) pk = fabs(L[i]); if (fabs(R[i]) > pk) pk = fabs(R[i]); }
        double g = s->peak / pk, e = 0, eh = 0, hl = 0, hr = 0, pl = 0, pr = 0, ah = exp(-TWO_PI * 4000.0 / SR), last = 0;
        char p[700]; snprintf(p, sizeof p, "%s/%s.wav", argv[1], s->name); FILE *w = fopen(p, "wb");
        snprintf(p, sizeof p, "%s/%s.pcm", argv[1], s->name); FILE *r = fopen(p, "wb");
        if (!w || !r) { fprintf(stderr, "cannot write into %s\n", argv[1]); return 1; }
        fwrite("RIFF", 1, 4, w); put32(w, 36u + (uint32_t)n * 4u); fwrite("WAVEfmt ", 1, 8, w); put32(w, 16); put16(w, 1); put16(w, 2);
        put32(w, SR); put32(w, SR * 4); put16(w, 4); put16(w, 16); fwrite("data", 1, 4, w); put32(w, (uint32_t)n * 4u);
        for (int i = 0; i < n; i++) {
            int l = (int)lrint(L[i] * g * 32767.0), rr = (int)lrint(R[i] * g * 32767.0);
            put16(w, l); put16(w, rr); put16(r, l); put16(r, rr);
            double x = (L[i] + R[i]) * 0.5 * g; e += x * x;
            hl = ah * (hl + x - pl); pl = x; (void)hr; (void)pr; eh += hl * hl;                    /* one-pole high-pass at 4 kHz */
            if (i >= n - 96 && fabs(x) > last) last = fabs(x);
        }
        fclose(w); fclose(r);
        printf("%-12s %7d %6.0f %6.3f %7.4f %7.2f%% %9.5f  %s\n", s->name, n, 1000.0 * n / SR, s->peak, sqrt(e / n), 100.0 * eh / (e > 0 ? e : 1), last, s->what);
        free(L); free(R);
    }
    return 0;
}
