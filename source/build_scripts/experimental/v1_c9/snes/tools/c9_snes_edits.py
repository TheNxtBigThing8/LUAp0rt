#!/usr/bin/env python3
"""LUAp0rt V1_C9 -- C9: SNES sound continuity (Claude Opus 5.5, 2026-12-02).

THE FAULT (V1_C8 hardware + PC probes): snes_audio_pull asked the core for `req` frames each video frame, and the core's
dsp_getSamples always resamples the LAST 534 sound-chip (DSP) samples, however many the chip produced since the previous
pull. In Star Fox, snes_runFrame's slices alternate 310.9 / 213.0 scanlines (vPos 225 -> 11, then 12 -> 225), so the chip
produces 634 / 434 samples in turn: ~100 samples are played twice, then ~100 skipped -- a click at almost every frame
boundary (the boundary step is 7-10x the in-frame step). Normal games produce 533-535 per frame, so the window fitted.

THE CORRECTION (adapter only; the core is V1_C4's, untouched): the pull reads the chip's own 1024-sample ring
(apu->dsp->sampleBuffer / sampleOffset, read-only) from where the previous pull stopped up to the chip's write position --
every sample produced, once, in order -- and resamples it with a CONTINUOUS fractional position carried from pull to pull:
  - the same ratio as before (534 chip samples per `req` output frames; PAL 641) and the same servo (req = 800 +- 4 from
    the ring fill: +-0.5 %), so pitch and the long-term rate are what the hardware-validated SNES-A2 path had;
  - the same sample-and-hold interpolation dsp_getSamples uses ((int) position), so the tone is unchanged;
  - the same ring, prefill, drain points and port: only WHERE the samples come from changes;
  - the output frames per pull vary with the chip (434 -> ~650, 634 -> ~950); the 8192-frame ring absorbs that;
  - if one emulated frame produced more than 1008 samples (the chip's 1024-sample ring has already overwritten the oldest:
    seen in Super Mario RPG scene changes, up to 1757 in one snes_runFrame; the old path loses them too), it takes every
    sample the ring still holds (the newest 1008), in order, and counts the rest as lost (resyncs, lost).
The return value stays the servo's request size (796 / 800 / 804), so main.c's SNES-A1 wrapper keeps counting the servo.
One announcement at the first pull and one window line per 600 pulls ("SNES C9: ...") go to the log.

INSERT-ONLY: the old pull stays verbatim in an #else branch (SNES_C9_CONTINUOUS=0 builds the old path); every inserted text
is wrapped in /*<C9*/ ... /*C9>*/ and deleting the marked regions gives V1_C4's files byte for byte (`--prove`).

Usage: c9_snes_edits.py --tree STAGED_TREE | --prove ORIGINAL_TREE STAGED_TREE
"""
import argparse, os, re, sys

sys.dont_write_bytecode = True
L, R = "/*<C9*/", "/*C9>*/"
MARKED = re.compile(re.escape(L) + r".*?" + re.escape(R), re.S)
FILES = ["adapters/snes/snes_audio.c", "adapters/snes/snes_audio.h"]

STATE = r'''/* V1_C9 C9 (Claude Opus 5.5, 2026-12-02): continuous sound resampling -- see snes_audio_pull below. */
#ifndef SNES_C9_CONTINUOUS
#define SNES_C9_CONTINUOUS 1
#endif
#if SNES_C9_CONTINUOUS
#include <stdio.h>
#include "apu.h"            /* Apu.dsp (read-only)                                  */
#include "dsp.h"            /* Dsp.sampleBuffer / sampleOffset: the chip's own ring  */
#define SNES_C9_RING 1024u  /* Dsp.sampleBuffer holds 0x400 stereo samples         */
static struct {
    u32 started, resyncs, lost, in, out;      /* resyncs, chip samples lost to them, consumed, frames pushed (totals) */
    u32 w_n, w_in, w_out, w_min, w_max;       /* the current 600-pull window                    */
    uint16_t rd;                              /* the next chip sample to read                  */
    double pos;                               /* fractional read position in the unread samples */
} C9;
#endif
'''

PULL = r'''#if SNES_C9_CONTINUOUS
unsigned snes_audio_pull(Snes *s)
{
    u32 fill, req, n, pushed = 0u;
    s32 err;
    uint16_t now;
    double step;
    const int16_t *buf;

    (void)pull_buf;
    if (!s || !s->apu || !s->apu->dsp) return 0u;

    /* The servo, exactly as before: +-4 frames per video frame (0.5 %) from the ring fill. */
    fill = ring_fill();
    err  = (s32)fill - (s32)SNES_AUDIO_TARGET_FILL;
    req  = SNES_AUDIO_FRAME_NOMINAL;
    if (err < -256)      req = SNES_AUDIO_FRAME_NOMINAL + 4u;
    else if (err > 256)  req = SNES_AUDIO_FRAME_NOMINAL - 4u;
    if (req < SNES_AUDIO_FRAME_MIN) req = SNES_AUDIO_FRAME_MIN;
    if (req > SNES_AUDIO_FRAME_MAX) req = SNES_AUDIO_FRAME_MAX;
    step = (s->palTiming ? 641.0 : 534.0) / (double)req;   /* dsp_getSamples' ratio: 534 chip samples -> req frames */

    buf = s->apu->dsp->sampleBuffer;
    now = s->apu->dsp->sampleOffset;
    if (!C9.started) {
        C9.started = 1u;
        C9.rd = (uint16_t)(now - (s->palTiming ? 641u : 534u));   /* the first pull: the last frame's samples, as before */
        C9.pos = 0.0;
        printf("SNES C9: continuous sound resampling ON -- every sound-chip sample once, in order (no fixed 534-sample window)\n");
    }
    n = (u32)(uint16_t)(now - C9.rd);
    if (n > SNES_C9_RING - 16u) {
        /* One emulated frame produced more than the chip's ring holds (seen in Super Mario RPG scene changes: up to 1757
         * samples in one snes_runFrame). The oldest are already overwritten -- in the old path too. Take every sample the
         * ring still holds (the newest RING - 16), in order, and count the rest as lost. */
        C9.resyncs++;
        C9.lost += n - (SNES_C9_RING - 16u);
        n = SNES_C9_RING - 16u;
        C9.rd = (uint16_t)(now - n);
    }
    while (C9.pos < (double)n) {                    /* sample-and-hold, as dsp_getSamples: the chip sample at (int) pos */
        u32 k = ((u32)(uint16_t)(C9.rd + (u32)C9.pos) & (SNES_C9_RING - 1u)) * 2u;
        ring_push(buf[k + 0u], buf[k + 1u]);
        pushed++;
        C9.pos += step;
    }
    C9.pos -= (double)n;
    C9.rd = now;

    C9.in += n; C9.out += pushed;
    if (!C9.w_n || n < C9.w_min) C9.w_min = n;
    if (n > C9.w_max) C9.w_max = n;
    C9.w_in += n; C9.w_out += pushed;
    if (++C9.w_n == 600u) {
        printf("SNES C9: 600 frames: sound-chip samples in %u (per frame %u-%u), frames out %u, resyncs %u (samples lost %u)\n",
               C9.w_in, C9.w_min, C9.w_max, C9.w_out, C9.resyncs, C9.lost);
        C9.w_n = 0u; C9.w_in = 0u; C9.w_out = 0u; C9.w_min = 0u; C9.w_max = 0u;
    }
    S.requested_last = req;
    return (unsigned)req;                           /* the servo's request size, as before (SNES-A1 counts it) */
}

void snes_audio_c9_stats(struct snes_c9_stats *out)
{
    if (!out) return;
    out->started = C9.started; out->resyncs = C9.resyncs; out->lost = C9.lost; out->in = C9.in; out->out = C9.out;
    out->rd = C9.rd; out->pos = C9.pos;
}
#else
'''


def ins(anchor, text):
    return (anchor, L + text + R)


EDITS = {
    "adapters/snes/snes_audio.c": [
        ins("#include \"snes_audio.h\"\n", STATE),
        ins("    S.nonzero = 0u; S.peak = 0u; S.requested_last = 0u;\n}\n\n", PULL),
        ins("    S.nonzero = 0u; S.peak = 0u; S.requested_last = 0u;\n",
            "#if SNES_C9_CONTINUOUS\n    C9.started = 0u; C9.resyncs = 0u; C9.lost = 0u; C9.in = 0u; C9.out = 0u; C9.w_n = 0u; C9.w_in = 0u; C9.w_out = 0u; C9.w_min = 0u; C9.w_max = 0u;   /* V1_C9 C9 */\n#endif\n"),
        ins("        ring_push(pull_buf[i * 2u + 0u], pull_buf[i * 2u + 1u]);\n\n    return (unsigned)req;\n}\n",
            "#endif /* SNES_C9_CONTINUOUS (V1_C9 C9) */\n"),
    ],
    "adapters/snes/snes_audio.h": [
        ins("void     snes_audio_stats(struct snes_audio_stats *out);\n",
            "/* V1_C9 C9: the continuous resampler's totals (tests and diagnostics). */\n"
            "struct snes_c9_stats { u32 started, resyncs, lost, in, out, rd; double pos; };\n"
            "void     snes_audio_c9_stats(struct snes_c9_stats *out);\n"),
    ],
}


def rd(p):
    with open(p, encoding="utf-8", newline="") as f: return f.read()


def wr(p, s):
    with open(p, "w", encoding="utf-8", newline="") as f: f.write(s)


def apply(tree):
    n = 0
    for rel in FILES:
        p = os.path.join(tree, *rel.split("/")); s = rd(p)
        for old, new in EDITS[rel]:
            c = s.count(old)
            if c == 0 and s.count(old.replace("\n", "\r\n")) == 1:
                old, new = old.replace("\n", "\r\n"), new.replace("\n", "\r\n"); c = 1
            if c != 1: sys.exit(f"FAIL: {rel}: expected 1 match, found {c}: {old[:80]!r}")
            s = s.replace(old, old + new); n += 1
        wr(p, s); print(f"  C9 {rel}: {len(EDITS[rel])} insertion(s)")
    print(f"V1_C9 C9 edits: {n} applied")


def prove(orig, new):
    bad = k = 0
    for rel in FILES:
        s = rd(os.path.join(new, *rel.split("/"))); o = rd(os.path.join(orig, *rel.split("/")))
        m = len(MARKED.findall(s)); k += m; st = MARKED.sub("", s)
        same = st == o and L not in st and R not in st
        print(f"  {'ok  ' if same else 'FAIL'}  {rel}: {m} marked insertion(s); minus them = the V1_C4 file {'byte for byte' if same else 'DIFFERS'}")
        bad += 0 if same else 1
    print(f"V1_C9 C9 INSERT-ONLY PROOF: {len(FILES)} file(s), {k} insertion(s): {'PASS' if not bad else 'FAIL'}")
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(); ap.add_argument("--tree"); ap.add_argument("--prove", nargs=2)
    a = ap.parse_args()
    if a.prove: return prove(*a.prove)
    if a.tree: apply(a.tree); return 0
    ap.error("--tree or --prove")


if __name__ == "__main__":
    sys.exit(main())
