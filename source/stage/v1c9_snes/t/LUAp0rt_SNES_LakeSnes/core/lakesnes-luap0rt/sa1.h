/* LUAp0rt SNES core fork -- sa1.h  (LUAPORT-NEW file, SNES-C1-A1 + C1-A2 + C1-A4 + C1-A5 + C1-A6)
 *
 * A1 (structural foundation): chip context, a second instance of the
 * existing LakeSnes Cpu as the SA-1 65C816, both bus views (S-CPU side and
 * SA-1 side), I-RAM, BW-RAM windows over the Cart battery RAM, fundamental
 * MMC ROM super-bank translation, deterministic reset.
 *
 * A2 (activation slice): cooperative cycle-debt scheduler driven by the
 * S-CPU master clock (cart_runChip from snes.c opcode boundaries); register
 * ownership; control/message registers (CCNT/SIE/SIC/SCNT/CIE/CIC, SFR/CFR);
 * S-CPU -> SA-1 IRQ (level) and NMI (edge); SA-1 -> S-CPU IRQ (shared line
 * with the H/V timer IRQ); CRV/CNV/CIV and SNV/SIV vector substitution at the
 * bus; normal SA-1 DMA; the arithmetic unit; per-CPU BW-RAM write
 * protection; bounded diagnostics; the candidate activation capability set.
 *
 * A4 (deferred-feature generation): character conversion type 1 (CC1) on
 * the S-CPU BW-RAM window $6000-$7FFF; a FAIL-CLOSED latch for every known
 * unsupported OPERATIONAL use of a deferred group (TIMER, VARBIT, BITMAP,
 * STATUS, CC2, the bank $40-$4F read while CC1 is armed, an I-RAM write-
 * protection request other than $FF, any cross-side read except the S-CPU
 * read of $2301, any cross-side write); per-register cross-side first-touch
 * diagnostics. The access that trips the latch keeps the A2/A3 behavior
 * (open bus / no effect); ending the session is the consumer's job.
 *
 * A5 (bitmap generation): the SA-1-side BW-RAM bitmap projection through
 * the $6000-$7FFF window of banks 00-3F / 80-BF ($2225 bit7), 2 or 4 bits
 * per pixel ($223F bit7), all 128 blocks; neutral one-time BITMAP format /
 * select / first-access diagnostics; a projected write that the per-CPU
 * BW-RAM protection rule rejects fails closed under the distinct group
 * BITMAP-WP (A5 SAFETY POLICY). A5 left the SA-1 banks $60-$6F unsupported.
 *
 * A6 (bitmap bank view): an SA-1 access to the banks $60-$6F is the bank
 * view of the same bitmap pixel space (pixel = address - $600000; format
 * from $223F bit7; independent of $2225); neutral one-time bank
 * diagnostics; a bank write follows BITMAP-WP unchanged. The S-CPU side of
 * $60-$6F stays unmapped (open bus, writes dropped); $70-$7F is unchanged.
 *
 * V1_C4 A7 (Claude Opus 5.5, 2026-11-30; implements the groups A4 left
 * fail-closed, from the public hardware description -- fullsnes -- in this
 * file's own style; no other emulator's code copied):
 *   CC1-WIN  the S-CPU read through banks $40-$4F while CC1 is armed takes
 *            the same character-conversion path as the $6000-$7FFF window
 *   CC2      the BRF ($2240-$224F): a write of $2247 / $224F while DCNT
 *            selects CC2 converts that row of 8 pixels into the I-RAM
 *            character pair at DDA; DCNT without DMAEN restarts the row count
 *   VARBIT   $2258 (length, fixed/auto mode), $2259-$225B (address; the
 *            $225B write clears the bit offset); $230C/$230D return the 16
 *            bits at the bit cursor, the $230D read advances it in auto mode
 *   TIMER    H/V (1364 master clocks per line, 262 lines) or linear (11 + 9
 *            bits) counters from the master clock since the last CTR write;
 *            HEN / VEN / both matches latch CFR.6 (SA-1 IRQ through CIE.6);
 *            $2302 latches HCR/VCR. The counters run while the SA-1 waits.
 *   IRAM-WP  $2229 (S-CPU) / $222A (SA-1): one write-enable bit per 256-byte
 *            I-RAM block, enforced for that CPU's writes once its register has
 *            been written (before that, writes are accepted: the A4 residual
 *            policy, kept). DMA and conversion buffer writes are not affected.
 *   STATUS   $230E reads $23 (PROVISIONAL: the documented chip version)
 *   XSIDE    a register the other CPU owns behaves as on hardware: the write
 *            has no effect, the read is open bus (diagnostic only)
 * Still fail-closed: BITMAP-WP (exact hardware behavior not established).
 * The fail-closed groups keep their numbers and names for the -724 path.
 *
 * Provenance: LUAPORT-NEW. Behavior implemented in the LakeSnes/LUAp0rt
 * architecture after studying available reference behavior and project
 * documentation; no verbatim Snes9x implementation code was intentionally
 * imported. This is not a clean-room claim and no legal conclusion about
 * derivative status is made. The A5 bitmap projection is written from the
 * A5-P0 semantic lock only (public documentation: fullsnes); the local Snes9x
 * snapshot's different 4bpp block base is a recorded reference disagreement,
 * not an implementation path. The A6 bank view is written from the A6-P0
 * semantic lock only (fullsnes; the frozen A5 helpers reused). */
#ifndef SA1_H
#define SA1_H

#include <stdint.h>
#include <stdbool.h>

typedef struct Sa1 Sa1;

#include "snes.h"
#include "cpu.h"

/* Deferred-group markers (one-time diagnostics; bit set on first touch).
   A2 implements CTRLIRQ, BWWP, DMA, MATH and most of STATUS; their bits are
   kept for numbering stability and are no longer latched by A2 code. */
enum {
  SA1_UNIMPL_CTRLIRQ = 1 << 0,  /* (A1 only) control/IRQ/vectors              */
  SA1_UNIMPL_TIMER   = 1 << 1,  /* $2210-$2215 writes, $2302-$2305 reads      */
  SA1_UNIMPL_BWWP    = 1 << 2,  /* (A1 only) BW-RAM write protection          */
  SA1_UNIMPL_IRAMWP  = 1 << 3,  /* $2229-$222A I-RAM write protection         */
  SA1_UNIMPL_DMA     = 1 << 4,  /* (A1 only) normal DMA                       */
  SA1_UNIMPL_CCDMA   = 1 << 5,  /* char conversion other than CC1 (A4): DCNT
                                   CDEN without the CC1 selection, $224x BRF */
  SA1_UNIMPL_MATH    = 1 << 6,  /* (A1 only) arithmetic unit                  */
  SA1_UNIMPL_VARBIT  = 1 << 7,  /* $2258-$225B writes, $230C-$230D reads      */
  SA1_UNIMPL_STATUS  = 1 << 8,  /* $230E version register read                */
  SA1_UNIMPL_BITMAP  = 1 << 9   /* (A1-A5) banks 60-6F bitmap view; A5 the
                                   $6000-$7FFF projection, A6 the bank view:
                                   both implemented, the bit is no longer
                                   latched (kept for numbering stability)    */
};

/* A2 capability bits. Each is contributed by the section that implements
   it (sa1.c); sa1_activation_ready() requires every bit in
   SA1_CAP_A2_REQUIRED, so a missing piece fails CLOSED (SA-1 REFUSE). */
enum {
  SA1_CAP_SCHED     = 1 << 0,   /* cycle-debt scheduler (sa1_run)            */
  SA1_CAP_CTRL      = 1 << 1,   /* CCNT reset/wait + message registers       */
  SA1_CAP_IRQ_S2C   = 1 << 2,   /* S-CPU -> SA-1 IRQ                         */
  SA1_CAP_NMI_S2C   = 1 << 3,   /* S-CPU -> SA-1 NMI                         */
  SA1_CAP_IRQ_C2S   = 1 << 4,   /* SA-1 -> S-CPU IRQ                         */
  SA1_CAP_VECTORS   = 1 << 5,   /* CRV/CNV/CIV + SNV/SIV                     */
  SA1_CAP_DMA       = 1 << 6,   /* normal DMA                                */
  SA1_CAP_MATH      = 1 << 7,   /* arithmetic unit                           */
  SA1_CAP_BWWP      = 1 << 8,   /* per-CPU BW-RAM write protection           */
  SA1_CAP_STATUS    = 1 << 9,   /* SFR/CFR/MR/OF reads                       */
  SA1_CAP_OWNERSHIP = 1 << 10,  /* register ownership                        */
  SA1_CAP_A2_REQUIRED = (1 << 11) - 1
};

/* Register sides (which CPU performs an access). */
enum { SA1_SIDE_SCPU = 1, SA1_SIDE_SA1 = 2 };

/* SNES-C1-A4 fail-closed groups (Sa1.fcGroup; 0 = nothing latched). Exact
   triggers (benign initialization writes never trigger):
     TIMER    SA-1 write of $220A with bit6 (CIE timer IRQ enable); SA-1 write
              of a non-zero value to $2210 (TMC); SA-1 read of $2302-$2305
     VARBIT   SA-1 read of $230C/$230D (writes of $2258-$225B alone: marker)
     BITMAP   (A4/A5) SA-1 access to banks $60-$6F. A6 implements that bank
              view, so no code triggers this group any more; it keeps its
              number and name (A5: the $6000-$7FFF projection is
              implemented; $223F / $2225 writes: neutral diagnostics)
     STATUS   S-CPU read of $230E (version register)
     CC2      SA-1 write to $2240-$224F while DCNT & $B0 == $A0
     CC1-WIN  S-CPU read through banks $40-$4F while CC1 is armed
     IRAM-WP  write of $2229 (S-CPU) / $222A (SA-1) with a value other than $FF
     XSIDE-R  any cross-side register read EXCEPT the S-CPU read of $2301
              (O-1: continues, open bus, diagnostic only)
     XSIDE-W  any cross-side register write
     BITMAP-WP (A5) an SA-1 projected $6000-$7FFF write (A6: or bank $60-$6F
              write) whose physical BW-RAM byte (before the wrap) the per-CPU
              protection rule rejects; the write is dropped.
              A5 SAFETY POLICY -- exact hardware bitmap-write protection
              behavior is not established. Appended last: earlier values keep
              their numbers. */
enum {
  SA1_FC_NONE = 0,
  SA1_FC_TIMER,
  SA1_FC_VARBIT,
  SA1_FC_BITMAP,
  SA1_FC_STATUS,
  SA1_FC_CC2,
  SA1_FC_CC1WIN,
  SA1_FC_IRAMWP,
  SA1_FC_XSIDE_R,
  SA1_FC_XSIDE_W,
  SA1_FC_BITMAP_WP,
  SA1_FC_COUNT
};

/* Scheduler safety cap: SA-1 opcodes per cart_runChip call. */
#define SA1_SCHED_CAP 262144u

/* Bounded diagnostics (fixed storage inside Sa1; no statics, no allocation).
   One-shot lines print at most once per sa1_reset generation; milestone
   summaries print only at the fixed frame milestones (at most 5/session). */
typedef struct Sa1Diag {
  uint64_t ops;            /* SA-1 opcodes run by the scheduler             */
  uint64_t opsInVblank;    /* ... of which while the S-CPU was in vblank    */
  uint64_t dmaBytes;
  uint64_t callsRunning, callsWaiting, callsHeld;
  uint32_t resetReleases;  /* CCNT RESB 1->0 edges                          */
  uint32_t ccntWrites, scntWrites;
  uint32_t msgToSa1, msgToScpu;          /* message nibble changes         */
  uint32_t irqToSa1Req, nmiToSa1Req;     /* S-CPU requests                 */
  uint32_t irqToScpuReq;                 /* SA-1 requests                  */
  uint32_t sa1IrqTaken, sa1NmiTaken;     /* CIV / CNV vector fetches       */
  uint32_t sivUsed, snvUsed;             /* S-CPU vector substitutions     */
  uint32_t dmaCount, dmaInvalid, dmaSameMem;
  uint32_t mathOps[3];                   /* multiply, divide, cumulative   */
  uint32_t bwScpuAccepted, bwScpuRejected, bwSa1Accepted, bwSa1Rejected;
  uint32_t xsideWrites, xsideReads;
  uint32_t schedCaps, schedZero;
  uint32_t maxCallOps;     /* largest catch-up in one call (stall/burst
                              indicator: stays small while the scheduler
                              runs at S-CPU opcode granularity)           */
  uint32_t once;                         /* SA1_ONCE_* bits                */
  uint8_t milestone;                     /* next milestone index           */
} Sa1Diag;

struct Sa1 {
  Snes* snes;          /* owning console (cart ROM/BW-RAM backing, open bus) */
  Cpu* cpu;            /* the SA-1 65C816: a second instance of the existing
                          LakeSnes Cpu, with SA-1-bus handlers. Never the
                          S-CPU; snes->cpu is only touched through the IRQ
                          line update (sa1_updateScpuIrq).                   */
  /* I-RAM: 2 KiB, shared between both CPUs. Hardware power-on content is
     undefined; sa1_reset ZEROES it as a deterministic choice (documented,
     not a hardware claim). */
  uint8_t iram[0x800];
  /* MMC super-bank registers ($2220-$2223): bit7 = LoROM-area remap enable,
     bits0-2 = 1 MiB ROM region. Reset 0x00/0x01/0x02/0x03 (identity). */
  uint8_t mmcBank[4];
  /* BW-RAM 8 KiB window selects: $2224 (S-CPU view) and $2225 (SA-1 view;
     bit7 selects the bitmap projection, implemented since A5; bits 0-6 are
     the block: 0..31 linear, 0..127 in the 1 MiB bitmap space). */
  uint8_t bwBlockScpu;
  uint8_t bwBlockSa1;
  bool bwBitmapSelected;
  /* Vectors: CRV/CNV/CIV (SA-1 CPU, written by the S-CPU) and SNV/SIV
     (S-CPU substitutes, written by the SA-1). */
  uint16_t crv, cnv, civ, snv, siv;
  /* Raw byte store for accepted $2200-$22FF writes (diagnostics only; no
     semantics are read from it). */
  uint8_t regRaw[0x100];
  /* SA-1-bus open-bus value (the S-CPU side uses snes->openBus). */
  uint8_t openBus;
  /* Control / message / interrupt state. Flags latch independently of the
     enables and are cleared only by SIC/CIC. */
  uint8_t ccnt;        /* $2200 stored bits: 6 RDYB, 5 RESB, 3-0 SMEG       */
  uint8_t sie;         /* $2201: 7 SA-1 IRQ enable, 5 CC-DMA IRQ enable     */
  uint8_t scnt;        /* $2209 stored bits: 6 SIVSW, 4 SNVSW, 3-0 CMEG     */
  uint8_t cie;         /* $220A: 7 S-CPU IRQ, 6 timer, 5 DMA, 4 NMI enables */
  uint8_t sfr;         /* S-CPU-visible flags: 7 SA-1 IRQ, 5 CC-DMA IRQ     */
  uint8_t cfr;         /* SA-1-visible flags: 7 IRQ, 6 timer, 5 DMA, 4 NMI  */
  bool nmiLevel;       /* effective NMI level (CFR.4 & CIE.4), edge source  */
  /* Normal DMA. */
  uint8_t dcnt;        /* $2230 */
  uint32_t sda, dda;   /* $2232-$2234, $2235-$2237 */
  uint16_t dtc;        /* $2238-$2239 */
  /* Arithmetic unit. */
  uint8_t mcnt;        /* $2250 bits 1-0 */
  uint16_t ma, mb;     /* $2251-$2252, $2253-$2254 */
  uint64_t mr;         /* 40-bit result, $2306-$230A */
  uint8_t of;          /* $230B bit7 (cumulative overflow) */
  /* BW-RAM write protection (per CPU). */
  uint8_t sbwe;        /* $2226 bit7: S-CPU writes into the protected area */
  uint8_t cbwe;        /* $2227 bit7: SA-1 writes into the protected area  */
  uint8_t bwpa;        /* $2228 bits 3-0: protected area = 0x100 << bwpa   */
  /* Scheduler (deterministic integer state). */
  uint64_t lastMaster; /* snes->cycles at the previous sa1_run            */
  int64_t debt;        /* master clocks the SA-1 still owes                */
  uint64_t cycles;     /* SA-1 cycles consumed (1 cycle = 2 master clocks) */
  /* Diagnostics (candidate-local, fixed storage). */
  uint32_t unimpl;       /* SA1_UNIMPL_* bits, latched once per group */
  uint32_t resets;       /* sa1_reset invocations                     */
  uint32_t testSteps;    /* sa1_testStep invocations (harness only)   */
  Sa1Diag diag;
  /* ---- SNES-C1-A4 state: kept OUTSIDE Sa1Diag, so the A2/A3 Sa1Diag layout
     and its once-bit semantics (hashed by the offline smoke digests) stay
     byte-for-byte unchanged. All of it is cleared by sa1_reset. */
  /* Character conversion type 1. $2231 (CDMA, both sides) is stored here;
     CC1 is armed by a $2236 write while DCNT selects CC1 and stays armed
     until a $2231 write with bit7 or sa1_reset. */
  uint8_t cdma;
  bool cc1Armed;
  /* Fail-closed latch: the FIRST unsupported operational access of a reset
     generation (SA1_FC_* group, side, 24-bit address or register, core
     frame). Later triggers are only counted. */
  uint8_t fcGroup;
  uint8_t fcSide;
  uint32_t fcAdr;
  uint32_t fcFrame;
  uint32_t fcCount;
  /* Per-register cross-side first touch: one bit per register $2200-$23FF
     for each side ([side - 1]); one "SA1 XSIDE R/W" line per bit. */
  uint8_t xsideSeenR[2][0x40];
  uint8_t xsideSeenW[2][0x40];
  /* Bounded A4 diagnostics. */
  uint32_t cc1Arms, cc1Ends, cc1Chars;
  uint32_t a4Once;
  /* ---- SNES-C1-A5 state (after the A4 tail; every earlier offset and the
     Sa1Diag layout are unchanged). $223F bit7 decoded: true = 2 bits per
     pixel, false = 4 (bitmap projection format). regRaw[0x3F] stays
     diagnostics-only. Cleared by sa1_reset. */
  bool bitmap2bpp;
  /* ---- V1_C4 A7 state (appended after the A5 tail; every earlier offset and
     the Sa1Diag layout are unchanged). Cleared by sa1_reset. */
  uint8_t brf[16];        /* $2240-$224F bitmap register file (CC2), one pixel per byte */
  uint8_t cc2Line;        /* CC2 row counter 0-15 (rows 8-15 = the second character)   */
  uint32_t va;            /* $2259-$225B variable-length bit data address              */
  uint8_t vbit;           /* bit offset inside va, 0-7                                 */
  uint8_t vbLen;          /* $2258 bits 3-0 as a length 1-16 (0 written = 16)          */
  bool vbAuto;            /* $2258 bit7: 1 = auto-increment at the $230D read          */
  uint8_t tmc;            /* $2210 bit7 linear (else H/V), bit1 VEN, bit0 HEN          */
  uint16_t hcnt, vcnt;    /* $2212-$2213 / $2214-$2215, 9 bits each                    */
  uint64_t timerBase;     /* master clock of the last CTR ($2211) write or reset       */
  uint64_t timerSeen;     /* master clock up to which timer matches were evaluated     */
  uint16_t hcr, vcr;      /* counters latched by the $2302 read                        */
  uint8_t siwp, ciwp;     /* $2229 / $222A I-RAM write enables, one bit per 256 bytes  */
  bool iwpSet[2];         /* per side ([side - 1]): the register was written at least once */
  uint32_t a7Once;        /* one-time A7 diagnostic lines                               */
  uint32_t cc2Rows, varbitReads, timerIrqs, iwpRejects;
};

/* Lifecycle. sa1_init allocates the context + second Cpu (session-scope
   allocation through the normal allocator). Returns NULL on failure. */
Sa1* sa1_init(Snes* snes);
void sa1_free(Sa1* sa1);
/* Full deterministic power-on re-init of SA-1 state. Cart BW-RAM (battery)
   is deliberately NOT touched, and the S-CPU IRQ line is NOT touched (the
   caller, snes_reset, owns the S-CPU reset state). */
void sa1_reset(Sa1* sa1);

/* Scheduler: catch the SA-1 up to the S-CPU master clock. Called by
   cart_runChip after every S-CPU opcode (SA-1 carts only). */
void sa1_run(Sa1* sa1);

/* S-CPU-side cart dispatch (cart.c type-4 rows). */
uint8_t sa1_scpuRead(Sa1* sa1, uint8_t bank, uint16_t adr);
void sa1_scpuWrite(Sa1* sa1, uint8_t bank, uint16_t adr, uint8_t val);

/* SA-1 CPU bus handlers (Cpu callbacks; mem == Sa1*). */
uint8_t sa1_cpuRead(void* mem, uint32_t adr);
void sa1_cpuWrite(void* mem, uint32_t adr, uint8_t val);
void sa1_cpuIdle(void* mem, bool waiting);

/* Interrupt lines. */
bool sa1_scpuIrqLine(Sa1* sa1);      /* SA-1 contribution to the S-CPU IRQ */
void sa1_updateScpuIrq(Sa1* sa1);    /* re-drive the shared S-CPU line     */
void sa1_updateSa1Irq(Sa1* sa1);     /* re-drive SA-1 IRQ level + NMI edge */

/* Implementation units (external so the activation gate can see them). */
void sa1_dmaNormal(Sa1* sa1);
void sa1_mathExec(Sa1* sa1);
bool sa1_bwWriteAllowed(Sa1* sa1, uint32_t off, int side);
/* V1_C4 A7: evaluate timer matches up to snes->cycles (sa1_run calls it every
   scheduler call; register writes of $2210-$2215 call it first). */
void sa1_timerUpdate(Sa1* sa1);

/* Candidate activation capability set (fail closed). */
uint32_t sa1_capabilities(void);
bool sa1_activation_ready(void);

/* SNES-C1-A4: upper-case name of a fail-closed group ("TIMER", "CC1-WIN",
   ...; "NONE" for 0 or an unknown value). */
const char* sa1_fcGroupName(int group);

/* A1 TEST-ONLY: advance the SA-1 CPU by one opcode (or its pending reset
   sequence). Exists solely for the offline harness; the consumer never
   calls it -- consumer execution goes through sa1_run. */
void sa1_testStep(Sa1* sa1);

#endif
