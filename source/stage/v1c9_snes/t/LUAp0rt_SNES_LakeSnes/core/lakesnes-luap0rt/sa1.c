/* LUAp0rt SNES core fork -- sa1.c  (LUAPORT-NEW file, SNES-C1-A1 + C1-A2 + C1-A4 + C1-A5 + C1-A6)
 *
 * A1: context + second LakeSnes Cpu instance, both bus views, I-RAM, BW-RAM
 * windows over the Cart battery RAM, fundamental MMC ROM translation,
 * deterministic reset.
 * A2: scheduler, ownership, control/message registers, interrupts in both
 * directions, vector substitution, normal DMA, arithmetic, per-CPU BW-RAM
 * write protection, diagnostics, activation capability set.
 * A4: character conversion type 1 (CC1), the fail-closed latch for known
 * unsupported operational use, per-register cross-side diagnostics.
 * A5: the SA-1-side BW-RAM bitmap projection through $6000-$7FFF ($2225
 * bit7; 2 or 4 bits per pixel from $223F bit7; all 128 blocks), neutral
 * BITMAP diagnostics, the BITMAP-WP fail-closed safety policy.
 * A6: the SA-1 banks $60-$6F as the bank view of the same bitmap pixel space
 * (pixel = address - $600000; format from $223F bit7; independent of $2225),
 * neutral one-time bank diagnostics; the S-CPU side is unchanged.
 * See sa1.h for the deferred list and the provenance statement (LUAPORT-NEW;
 * no verbatim Snes9x code intentionally imported; not a clean-room claim).
 *
 * Honesty rule for deferred groups: writes are stored raw and latched in
 * sa1->unimpl with a one-time log line; reads of unimplemented status space
 * return open bus. Nothing fakes success. Since A4 an OPERATIONAL use of a
 * deferred group additionally trips the fail-closed latch (sa1_failClosed):
 * the access keeps that behavior and the consumer ends the session.
 *
 * PROVISIONAL (A4, not hardware-proven; pinned by host fixtures): CC1
 * conversion is instantaneous at the character's first-byte read; it reads
 * BW-RAM only (never writes it) and writes only the I-RAM buffer at DDA.
 *
 * PROVISIONAL emulator choices (not hardware-proven; pinned by host tests):
 *   - SA-1 cycle cost: 1 SA-1 cycle (2 master clocks) per access/idle,
 *     2 cycles per BW-RAM access; no bus-contention model.
 *   - Normal DMA is instantaneous at the trigger write; DTC = 0 moves no
 *     bytes and still completes; same-memory transfers run as a forward
 *     byte copy; source class 3 reads as I-RAM; DMA writes into BW-RAM are
 *     not subject to BW-RAM write protection.
 *   - Arithmetic results are instantaneous; cumulative overflow is bit 40 of
 *     the 64-bit sum; division by zero yields MR = 0.
 *   - Vector substitution is address-based (00:FFEA/B, 00:FFEE/F, 00:FFFC/D);
 *     data reads of those addresses are substituted too.
 *
 * A5 PROJECT POLICY (not hardware-established; pinned by host tests): a
 * bitmap projection read returns its pixel zero-extended. The defined low 2
 * or 4 bits follow the documented packed format; the zero upper bits are a
 * project choice, because the available documentation leaves them unresolved.
 * A5 SAFETY POLICY (not hardware-established): a projected write whose
 * physical BW-RAM byte the existing per-CPU protection rule rejects is
 * dropped and fails closed (BITMAP-WP); the exact hardware behavior of
 * protection for bitmap writes is not established.
 * A6 (inherited policies, not hardware-established): the bank view wraps
 * its packed byte to the installed BW-RAM size like every other path (an
 * out-of-range alias on small BW-RAM is LUAp0rt policy), reads without
 * BW-RAM return open bus, an access costs the provisional 2 cycles, and a
 * bank write follows the A5 BITMAP-WP safety policy unchanged. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "sa1.h"
#include "snes.h"
#include "cpu.h"
#include "cart.h"

/* One-shot diagnostic bits (Sa1Diag.once), cleared by sa1_reset. */
enum {
  SA1_ONCE_RELEASE   = 1 << 0,
  SA1_ONCE_FIRST_OP  = 1 << 1,
  SA1_ONCE_CCNT      = 1 << 2,
  SA1_ONCE_IRQ_SCPU  = 1 << 3,
  SA1_ONCE_SIV       = 1 << 4,
  SA1_ONCE_SNV       = 1 << 5,
  SA1_ONCE_DMA       = 1 << 6,
  SA1_ONCE_MATH      = 1 << 7,
  SA1_ONCE_BWREJ_S   = 1 << 8,
  SA1_ONCE_BWREJ_C   = 1 << 9,
  SA1_ONCE_XSIDE_W   = 1 << 10,
  SA1_ONCE_XSIDE_R   = 1 << 11,
  SA1_ONCE_CAP       = 1 << 12,
  SA1_ONCE_ZERO      = 1 << 13,
  SA1_ONCE_DMA_BAD   = 1 << 14,
  SA1_ONCE_DMA_SAME  = 1 << 15,
  SA1_ONCE_CIV       = 1 << 16,
  SA1_ONCE_CNV       = 1 << 17
};

/* Frame milestones for the bounded summary line (at most 5 per session). */
static const uint32_t sa1_milestoneFrames[5] = { 1u, 60u, 600u, 3600u, 18000u };

static bool sa1_once(Sa1* sa1, uint32_t bit) {
  if(sa1->diag.once & bit) return false;
  sa1->diag.once |= bit;
  return true;
}

static const char* sa1_sideName(int side) {
  return side == SA1_SIDE_SCPU ? "S-CPU" : "SA-1";
}

/* One-time deferred-group diagnostic: "SA1 UNIMPL <GROUP>" appears at most
   once per group per sa1_reset generation. */
static void sa1_unimpl(Sa1* sa1, uint32_t bit, const char* group) {
  if(sa1->unimpl & bit) return;
  sa1->unimpl |= bit;
  printf("SA1 UNIMPL %s\n", group);
}

/* ------------------------------------------------- fail-closed (A4) ----- */

/* A4 one-shot bits (Sa1.a4Once; never Sa1Diag.once), cleared by sa1_reset.
   SNES-C1-A5 adds its bitmap one-shot bits to the same word, SNES-C1-A6 its
   bank-view bits. */
enum {
  SA1_A4ONCE_CC1ARM = 1 << 0,
  SA1_A4ONCE_CC1END = 1 << 1,
  SA1_A5ONCE_BMFORMAT = 1 << 2,   /* first $223F write                 */
  SA1_A5ONCE_BMSELECT = 1 << 3,   /* first $2225 write with bit7       */
  SA1_A5ONCE_BMFIRST2 = 1 << 4,   /* first 2 bpp projection access     */
  SA1_A5ONCE_BMFIRST4 = 1 << 5,   /* first 4 bpp projection access     */
  SA1_A5ONCE_BMWP     = 1 << 6,   /* first BITMAP-WP policy rejection  */
  SA1_A6ONCE_BANK2R   = 1 << 7,   /* first 2 bpp bank-view read        */
  SA1_A6ONCE_BANK2W   = 1 << 8,   /* first 2 bpp bank-view write       */
  SA1_A6ONCE_BANK4R   = 1 << 9,   /* first 4 bpp bank-view read        */
  SA1_A6ONCE_BANK4W   = 1 << 10   /* first 4 bpp bank-view write       */
};

static bool sa1_a4Once(Sa1* sa1, uint32_t bit) {
  if(sa1->a4Once & bit) return false;
  sa1->a4Once |= bit;
  return true;
}

static const char* const sa1_fcNames[SA1_FC_COUNT] = {
  "NONE", "TIMER", "VARBIT", "BITMAP", "STATUS", "CC2", "CC1-WIN", "IRAM-WP",
  "XSIDE-R", "XSIDE-W", "BITMAP-WP"
};

const char* sa1_fcGroupName(int group) {
  if(group <= SA1_FC_NONE || group >= SA1_FC_COUNT) return sa1_fcNames[SA1_FC_NONE];
  return sa1_fcNames[group];
}

/* Known-unsupported OPERATIONAL use of an SA-1 feature never continues
   silently. The first trigger of a reset generation is latched (group, side,
   address, core frame) with exactly one "SA1 FAIL-CLOSED" line; later
   triggers are only counted. The tripping access itself keeps its A2/A3
   behavior -- the caller still returns open bus / drops the write -- and the
   consumer ends the session (status -724, no boundary commit). */
static void sa1_failClosed(Sa1* sa1, int group, uint32_t adr, int side) {
  sa1->fcCount++;
  if(sa1->fcGroup != SA1_FC_NONE) return;
  sa1->fcGroup = (uint8_t)group;
  sa1->fcSide = (uint8_t)side;
  sa1->fcAdr = adr & 0xffffff;
  sa1->fcFrame = sa1->snes->frames;
  if(sa1->fcAdr > 0xffff) {
    printf("SA1 FAIL-CLOSED %s $%06X by %s f=%u\n", sa1_fcGroupName(group), sa1->fcAdr,
           sa1_sideName(side), sa1->fcFrame);
  } else {
    printf("SA1 FAIL-CLOSED %s $%04X by %s f=%u\n", sa1_fcGroupName(group), sa1->fcAdr,
           sa1_sideName(side), sa1->fcFrame);
  }
}

/* V1_C4 A7 one-shot bits (Sa1.a7Once), cleared by sa1_reset. */
enum {
  SA1_A7ONCE_CC1WIN   = 1 << 0,
  SA1_A7ONCE_CC2      = 1 << 1,
  SA1_A7ONCE_VARBIT   = 1 << 2,
  SA1_A7ONCE_TIMER    = 1 << 3,
  SA1_A7ONCE_TIMERIRQ = 1 << 4,
  SA1_A7ONCE_IWP      = 1 << 5,
  SA1_A7ONCE_IWPREJ   = 1 << 6,
  SA1_A7ONCE_VC       = 1 << 7
};

static bool sa1_a7Once(Sa1* sa1, uint32_t bit) {
  if(sa1->a7Once & bit) return false;
  sa1->a7Once |= bit;
  return true;
}

/* Per-register first touch over $2200-$23FF: true exactly once per register
   for the given side map, so every distinct wrong-side register gets its own
   bounded line (the A2 single latch could hide later registers). */
static bool sa1_firstTouch(uint8_t* map, uint16_t adr) {
  uint32_t i = (uint32_t)(adr - 0x2200) & 0x1ff;
  uint8_t bit = (uint8_t)(1u << (i & 7));
  if(map[i >> 3] & bit) return false;
  map[i >> 3] |= bit;
  return true;
}

/* ------------------------------------------------------------ lifecycle -- */

Sa1* sa1_init(Snes* snes) {
  Sa1* sa1 = malloc(sizeof(Sa1));
  if(sa1 == NULL) return NULL;
  memset(sa1, 0, sizeof(Sa1));
  sa1->snes = snes;
  sa1->cpu = cpu_init(sa1, sa1_cpuRead, sa1_cpuWrite, sa1_cpuIdle);
  if(sa1->cpu == NULL) {
    free(sa1);
    return NULL;
  }
  sa1_reset(sa1);
  sa1->resets = 0; /* lifecycle init is not a counted session reset */
  return sa1;
}

void sa1_free(Sa1* sa1) {
  if(sa1 == NULL) return;
  cpu_free(sa1->cpu);
  free(sa1);
}

void sa1_reset(Sa1* sa1) {
  /* Deterministic power-on state. Only SA-1-owned state is touched: the
     Cart battery RAM (BW-RAM backing) is preserved, and the S-CPU (incl.
     its IRQ line) is never touched -- snes_reset owns the S-CPU reset. */
  memset(sa1->iram, 0, sizeof(sa1->iram)); /* hardware-undefined; zeroed for
                                              determinism (documented choice) */
  memset(sa1->regRaw, 0, sizeof(sa1->regRaw));
  sa1->mmcBank[0] = 0x00;  /* CXB: banks 00-1F / C0-CF <- ROM region 0 */
  sa1->mmcBank[1] = 0x01;  /* DXB: banks 20-3F / D0-DF <- ROM region 1 */
  sa1->mmcBank[2] = 0x02;  /* EXB: banks 80-9F / E0-EF <- ROM region 2 */
  sa1->mmcBank[3] = 0x03;  /* FXB: banks A0-BF / F0-FF <- ROM region 3 */
  sa1->regRaw[0x20] = 0x00;
  sa1->regRaw[0x21] = 0x01;
  sa1->regRaw[0x22] = 0x02;
  sa1->regRaw[0x23] = 0x03;
  sa1->bwBlockScpu = 0;
  sa1->bwBlockSa1 = 0;
  sa1->bwBitmapSelected = false;
  sa1->crv = 0;
  sa1->cnv = 0;
  sa1->civ = 0;
  sa1->snv = 0;
  sa1->siv = 0;
  /* $2200 power-on: SA-1 held in reset (RESB). */
  sa1->ccnt = 0x20;
  sa1->regRaw[0x00] = 0x20;
  sa1->sie = 0;
  sa1->scnt = 0;
  sa1->cie = 0;
  sa1->sfr = 0;
  sa1->cfr = 0;
  sa1->nmiLevel = false;
  sa1->dcnt = 0;
  sa1->sda = 0;
  sa1->dda = 0;
  sa1->dtc = 0;
  sa1->mcnt = 0;
  sa1->ma = 0;
  sa1->mb = 0;
  sa1->mr = 0;
  sa1->of = 0;
  /* BW-RAM power-on: both write enables off, protected area = all
     (0x100 << 15 covers any BW-RAM size). */
  sa1->sbwe = 0;
  sa1->cbwe = 0;
  sa1->bwpa = 0x0f;
  sa1->regRaw[0x28] = 0xff;
  sa1->openBus = 0;
  sa1->lastMaster = 0;
  sa1->debt = 0;
  sa1->cycles = 0;
  sa1->unimpl = 0;
  sa1->testSteps = 0;
  /* A4 state: CC1 disarmed and CDMA cleared, fail-closed latch and
     per-register first-touch maps cleared, A4 diagnostics zeroed. */
  sa1->cdma = 0;
  sa1->cc1Armed = false;
  sa1->fcGroup = SA1_FC_NONE;
  sa1->fcSide = 0;
  sa1->fcAdr = 0;
  sa1->fcFrame = 0;
  sa1->fcCount = 0;
  memset(sa1->xsideSeenR, 0, sizeof(sa1->xsideSeenR));
  memset(sa1->xsideSeenW, 0, sizeof(sa1->xsideSeenW));
  sa1->cc1Arms = 0;
  sa1->cc1Ends = 0;
  sa1->cc1Chars = 0;
  sa1->a4Once = 0;
  sa1->bitmap2bpp = false;   /* A5: projection format 4 bpp until $223F is written */
  /* V1_C4 A7 state: CC2 row count, variable-bit cursor, timer (counting from
     now, no match armed), I-RAM write enables unconfigured, diagnostics. */
  memset(sa1->brf, 0, sizeof(sa1->brf));
  sa1->cc2Line = 0;
  sa1->va = 0;
  sa1->vbit = 0;
  sa1->vbLen = 16;
  sa1->vbAuto = false;
  sa1->tmc = 0;
  sa1->hcnt = 0;
  sa1->vcnt = 0;
  sa1->timerBase = sa1->snes->cycles;
  sa1->timerSeen = sa1->snes->cycles;
  sa1->hcr = 0;
  sa1->vcr = 0;
  sa1->siwp = 0;
  sa1->ciwp = 0;
  sa1->iwpSet[0] = false;
  sa1->iwpSet[1] = false;
  sa1->a7Once = 0;
  sa1->cc2Rows = 0;
  sa1->varbitReads = 0;
  sa1->timerIrqs = 0;
  sa1->iwpRejects = 0;
  memset(&sa1->diag, 0, sizeof(sa1->diag));
  cpu_reset(sa1->cpu, true); /* reset sequence will fetch 00:FFFC/D -> CRV */
  sa1->resets++;
}

/* --------------------------------------------------- interrupt lines ----- */
#define SA1_IMPL_IRQ_S2C SA1_CAP_IRQ_S2C
#define SA1_IMPL_NMI_S2C SA1_CAP_NMI_S2C
#define SA1_IMPL_IRQ_C2S SA1_CAP_IRQ_C2S

/* SA-1 -> S-CPU: latched SFR flags gated by the SIE enables. */
bool sa1_scpuIrqLine(Sa1* sa1) {
  return (sa1->sfr & sa1->sie & 0xa0) != 0;
}

/* The S-CPU IRQ input is shared by the H/V timer (snes->inIrq) and the
   SA-1; both sources are ORed every time either side changes. */
void sa1_updateScpuIrq(Sa1* sa1) {
  Snes* snes = sa1->snes;
  cpu_setIrq(snes->cpu, snes->inIrq || sa1_scpuIrqLine(sa1));
}

/* S-CPU -> SA-1: IRQ is a level (CFR flags & CIE enables, bits 7/6/5);
   NMI is an edge on the effective level CFR.4 & CIE.4 (cpu_nmi latches, so
   it is raised only on a 0 -> 1 transition, never re-raised while held). */
void sa1_updateSa1Irq(Sa1* sa1) {
  bool level;
  cpu_setIrq(sa1->cpu, (sa1->cfr & sa1->cie & 0xe0) != 0);
  level = (sa1->cfr & sa1->cie & 0x10) != 0;
  if(level && !sa1->nmiLevel) cpu_nmi(sa1->cpu);
  sa1->nmiLevel = level;
}

/* --------------------------------------------------------- ROM mapping -- */

/* Fundamental MMC super-bank translation, identical for both CPUs' views.
 * LoROM areas (system banks, adr >= 0x8000):
 *   banks 00-1F use CXB, 20-3F DXB, 80-9F EXB, A0-BF FXB; the register's
 *   1 MiB region replaces the identity region only when bit7 is set.
 * HiROM-style areas (banks C0-FF, any adr):
 *   C0-CF CXB, D0-DF DXB, E0-EF EXB, F0-FF FXB; the register's region is
 *   always used (reset defaults are the identity 0,1,2,3).
 * The final offset is masked by romSize-1 (power of two), so no access can
 * leave the ROM buffer. Returns open bus when no ROM is loaded. */
static uint8_t sa1_readRom(Sa1* sa1, uint8_t bank, uint16_t adr) {
  Cart* cart = sa1->snes->cart;
  uint32_t off;
  if(cart->rom == NULL || cart->romSize == 0) return sa1->snes->openBus;
  if(bank >= 0xc0) {
    uint32_t region = sa1->mmcBank[(bank >> 4) & 0x3] & 0x7;
    off = (region << 20) | ((uint32_t)(bank & 0xf) << 16) | adr;
  } else {
    uint8_t b = bank & 0x7f;           /* 00-1F,20-3F (and 80-BF mirrors) */
    uint32_t idx = (bank & 0x80) ? ((b >> 5) + 2) : (b >> 5);
    uint8_t sel = sa1->mmcBank[idx];
    uint32_t region = (sel & 0x80) ? (sel & 0x7) : idx;
    off = (region << 20) | ((uint32_t)(b & 0x1f) << 15) | (adr & 0x7fff);
  }
  return cart->rom[off & (cart->romSize - 1)];
}

/* ------------------------------------------------------------- BW-RAM --- */
#define SA1_IMPL_BWWP SA1_CAP_BWWP

static uint8_t sa1_bwReadAt(Sa1* sa1, uint32_t off) {
  Cart* cart = sa1->snes->cart;
  if(cart->ram == NULL || cart->ramSize == 0) return sa1->snes->openBus;
  return cart->ram[off & (cart->ramSize - 1)];
}

/* Per-CPU write protection. The protected area is the first 0x100 << BWPA
   bytes of the 18-bit BW-RAM offset space (common to both CPUs). Inside it
   an S-CPU write needs SBWE and an SA-1 write needs CBWE; neither enable
   grants the other CPU anything. Outside it writes proceed normally. */
bool sa1_bwWriteAllowed(Sa1* sa1, uint32_t off, int side) {
  if((off & 0x3ffff) >= (0x100u << sa1->bwpa)) return true;
  if(side == SA1_SIDE_SCPU) return sa1->sbwe != 0;
  return sa1->cbwe != 0;
}

static void sa1_bwWriteAt(Sa1* sa1, uint32_t off, uint8_t val, int side) {
  Cart* cart = sa1->snes->cart;
  uint32_t idx;
  if(cart->ram == NULL || cart->ramSize == 0) return;
  if(!sa1_bwWriteAllowed(sa1, off, side)) {
    if(side == SA1_SIDE_SCPU) {
      sa1->diag.bwScpuRejected++;
      if(sa1_once(sa1, SA1_ONCE_BWREJ_S)) printf("SA1 BW-WP REJECT S-CPU off=$%05X\n", off & 0x3ffff);
    } else {
      sa1->diag.bwSa1Rejected++;
      if(sa1_once(sa1, SA1_ONCE_BWREJ_C)) printf("SA1 BW-WP REJECT SA-1 off=$%05X\n", off & 0x3ffff);
    }
    return;
  }
  if(side == SA1_SIDE_SCPU) sa1->diag.bwScpuAccepted++;
  else sa1->diag.bwSa1Accepted++;
  idx = off & (cart->ramSize - 1);
  if(cart->ram[idx] != val) {
    cart->ram[idx] = val;
    cart->batteryDirty = true;
  }
}

/* -------------------------------------------- bitmap projection (A5) ---- */

/* SA-1 view of $6000-$7FFF while $2225 bit7 selects the bitmap source (the
 * A5-P0 semantic lock, D-BLK). Each byte address of the window is ONE pixel
 * of the 1 MiB virtual bitmap space; its 20-bit pixel number is the $2225
 * block (bits 0-6, 128 blocks of 8 KiB) joined with the 13-bit window
 * offset. $223F bit7 packs four 2-bit or two 4-bit pixels into each physical
 * BW-RAM byte, the lowest-numbered pixel in the least significant bits:
 *     2 bpp  byte = pixel / 4, field bits 2 * (pixel % 4) .. +1
 *     4 bpp  byte = pixel / 2, field bits 4 * (pixel % 2) .. +3
 * `byte` is the physical BW-RAM offset BEFORE the ramSize wrap; every access
 * then wraps it exactly like the linear paths (& ramSize - 1). The returned
 * value is the field mask.
 * A6 (A6-P0 lock, D6-ADDR): an SA-1 access to the banks $60-$6F is the bank
 * view of the SAME pixel space. Its pixel number is the address minus
 * $600000 (16 banks of 64 Ki pixels = the 1 Mi pixels of the 128 window
 * blocks), independent of $2225; the packing above applies unchanged. */
static bool sa1_bitmapBank(uint32_t fulladr) {
  uint32_t bank = fulladr >> 16;
  return bank >= 0x60 && bank < 0x70;
}

static uint32_t sa1_bitmapLocate(Sa1* sa1, uint32_t fulladr, uint16_t adr, uint32_t* pixel,
                                 uint32_t* byte, uint32_t* shift) {
  uint32_t p = ((uint32_t)sa1->bwBlockSa1 << 13) | (uint32_t)(adr & 0x1fff);
  uint32_t perByte = sa1->bitmap2bpp ? 4u : 2u;
  uint32_t width = 8u / perByte;               /* bits per pixel: 2 or 4 */
  if(sa1_bitmapBank(fulladr)) p = fulladr - 0x600000u;   /* A6: bank view */
  *pixel = p;
  *byte = p / perByte;
  *shift = (p % perByte) * width;
  return (1u << width) - 1u;
}

/* One-time first-access line per projection format (bounded diagnostics).
   A6: the bank view has its own line per format AND direction, without the
   $2225 field (the bank view does not use $2225). */
static void sa1_bitmapFirst(Sa1* sa1, uint32_t fulladr, const char* kind,
                            uint32_t pixel, uint32_t byte) {
  uint32_t bit = sa1->bitmap2bpp ? SA1_A5ONCE_BMFIRST2 : SA1_A5ONCE_BMFIRST4;
  unsigned bmap = (sa1->bwBitmapSelected ? 0x80u : 0u) | sa1->bwBlockSa1;
  bool bank = sa1_bitmapBank(fulladr);
  if(bank && kind[0] == 'W') bit = sa1->bitmap2bpp ? SA1_A6ONCE_BANK2W : SA1_A6ONCE_BANK4W;
  else if(bank) bit = sa1->bitmap2bpp ? SA1_A6ONCE_BANK2R : SA1_A6ONCE_BANK4R;
  if(!sa1_a4Once(sa1, bit)) return;
  if(bank) {
    printf("SA1 BITMAP BANK %uBPP FIRST %s $%06X by SA-1 v=$%05X b=$%05X cbwe=$%02X bwpa=$%02X f=%u\n",
           sa1->bitmap2bpp ? 2u : 4u, kind, fulladr, pixel, byte, sa1->cbwe, sa1->bwpa, sa1->snes->frames);
    return;
  }
  if(fulladr > 0xffff) {
    printf("SA1 BITMAP %uBPP FIRST %s $%06X by SA-1 bmap=$%02X v=$%05X b=$%05X cbwe=$%02X bwpa=$%02X f=%u\n",
           sa1->bitmap2bpp ? 2u : 4u, kind, fulladr, bmap, pixel, byte, sa1->cbwe, sa1->bwpa,
           sa1->snes->frames);
  } else {
    printf("SA1 BITMAP %uBPP FIRST %s $%04X by SA-1 bmap=$%02X v=$%05X b=$%05X cbwe=$%02X bwpa=$%02X f=%u\n",
           sa1->bitmap2bpp ? 2u : 4u, kind, fulladr, bmap, pixel, byte, sa1->cbwe, sa1->bwpa,
           sa1->snes->frames);
  }
}

/* Projected read: the addressed pixel, zero-extended (the zero upper bits
   are A5 PROJECT POLICY, not hardware-established). Never touches the
   linear Sa1Diag BW-RAM counters, never dirties the battery. Serves the
   $6000-$7FFF window and (A6) the bank view alike. */
static uint8_t sa1_bitmapRead(Sa1* sa1, uint32_t fulladr, uint16_t adr) {
  Cart* cart = sa1->snes->cart;
  uint32_t pixel, byte, shift, mask;
  mask = sa1_bitmapLocate(sa1, fulladr, adr, &pixel, &byte, &shift);
  if(cart->ram == NULL || cart->ramSize == 0) return sa1_bwReadAt(sa1, byte);  /* no BW-RAM: open bus */
  sa1_bitmapFirst(sa1, fulladr, "R", pixel, byte);
  return (uint8_t)((cart->ram[byte & (cart->ramSize - 1)] >> shift) & mask);
}

/* Projected write: read-modify-write of the one pixel field; the other
   pixels of the byte are kept and the upper bits of `val` are ignored. The
   existing per-CPU protection rule is applied to the physical byte; when it
   rejects, the write is dropped and the access fails closed as BITMAP-WP
   (A5 SAFETY POLICY; no UNIMPL marker -- the projection is implemented).
   A6: bank-view writes take the same path, the same policy unchanged. */
static void sa1_bitmapWrite(Sa1* sa1, uint32_t fulladr, uint16_t adr, uint8_t val) {
  Cart* cart = sa1->snes->cart;
  uint32_t pixel, byte, shift, mask, idx;
  uint8_t merged;
  mask = sa1_bitmapLocate(sa1, fulladr, adr, &pixel, &byte, &shift);
  if(cart->ram == NULL || cart->ramSize == 0) return;                     /* no BW-RAM: no effect */
  sa1_bitmapFirst(sa1, fulladr, "W", pixel, byte);
  if(!sa1_bwWriteAllowed(sa1, byte, SA1_SIDE_SA1)) {
    if(sa1_a4Once(sa1, SA1_A5ONCE_BMWP)) {
      if(fulladr > 0xffff) {
        printf("SA1 BITMAP-WP REJECT $%06X b=$%05X cbwe=$%02X bwpa=$%02X f=%u\n",
               fulladr, byte, sa1->cbwe, sa1->bwpa, sa1->snes->frames);
      } else {
        printf("SA1 BITMAP-WP REJECT $%04X b=$%05X cbwe=$%02X bwpa=$%02X f=%u\n",
               fulladr, byte, sa1->cbwe, sa1->bwpa, sa1->snes->frames);
      }
    }
    sa1_failClosed(sa1, SA1_FC_BITMAP_WP, fulladr, SA1_SIDE_SA1);
    return;
  }
  idx = byte & (cart->ramSize - 1);
  merged = (uint8_t)((cart->ram[idx] & ~(mask << shift)) | ((val & mask) << shift));
  if(cart->ram[idx] != merged) {
    cart->ram[idx] = merged;
    cart->batteryDirty = true;
  }
}

/* ---------------------------------------------------------------- DMA ---- */
#define SA1_IMPL_DMA SA1_CAP_DMA

/* ROM-class source byte: only ROM-mapped SA-1 addresses are ROM. */
static uint8_t sa1_dmaRomByte(Sa1* sa1, uint32_t a, bool* bad) {
  uint8_t bank = (uint8_t)(a >> 16);
  uint16_t adr = (uint16_t)(a & 0xffff);
  if(bank >= 0xc0 || ((bank & 0x7f) < 0x40 && adr >= 0x8000)) return sa1_readRom(sa1, bank, adr);
  *bad = true;
  return sa1->openBus;
}

/* Normal DMA (DCNT bit5 clear). Source class DCNT bits1-0 (0 ROM, 1 BW-RAM,
   2 I-RAM, 3 provisional: as I-RAM); destination DCNT bit2 (0 I-RAM,
   1 BW-RAM). Every byte address is computed and masked individually, so
   wrap-around is defined and no access can leave its backing store; no
   heap, no memcpy/memmove. Completion latches CFR.5 (SA-1 IRQ via CIE.5). */
void sa1_dmaNormal(Sa1* sa1) {
  Cart* cart = sa1->snes->cart;
  uint8_t sd = sa1->dcnt & 0x3;
  bool toBw = (sa1->dcnt & 0x4) != 0;
  bool bad = false;
  uint32_t i, n = sa1->dtc;
  sa1->diag.dmaCount++;
  if(sa1_once(sa1, SA1_ONCE_DMA)) {
    printf("SA1 FIRST DMA sd=%u dd=%u src=$%06X dst=$%06X len=%u\n",
           (unsigned)sd, toBw ? 1u : 0u, sa1->sda & 0xffffff, sa1->dda & 0xffffff, n);
  }
  if(sd == 3) { bad = true; sd = 2; }
  if((sd == 2 && !toBw) || (sd == 1 && toBw)) {
    sa1->diag.dmaSameMem++;
    if(sa1_once(sa1, SA1_ONCE_DMA_SAME)) printf("SA1 DMA SAME-MEM (provisional forward copy)\n");
  }
  if(toBw && (cart->ram == NULL || cart->ramSize == 0)) bad = true;
  for(i = 0; i < n; i++) {
    uint8_t b;
    if(sd == 0) {
      b = sa1_dmaRomByte(sa1, (sa1->sda + i) & 0xffffff, &bad);
    } else if(sd == 1) {
      b = (cart->ram != NULL && cart->ramSize != 0)
            ? cart->ram[(sa1->sda + i) & (cart->ramSize - 1)] : sa1->openBus;
    } else {
      b = sa1->iram[(sa1->sda + i) & 0x7ff];
    }
    if(toBw) {
      if(cart->ram != NULL && cart->ramSize != 0) {
        uint32_t idx = (sa1->dda + i) & (cart->ramSize - 1);
        if(cart->ram[idx] != b) {
          cart->ram[idx] = b;
          cart->batteryDirty = true;
        }
      }
    } else {
      sa1->iram[(sa1->dda + i) & 0x7ff] = b;
    }
  }
  if(bad) {
    sa1->diag.dmaInvalid++;
    if(sa1_once(sa1, SA1_ONCE_DMA_BAD)) printf("SA1 DMA INVALID source/destination class (provisional)\n");
  }
  sa1->diag.dmaBytes += n;
  sa1->cfr |= 0x20;
  sa1_updateSa1Irq(sa1);
}

/* ------------------------------------- character conversion type 1 (A4) -- */

/* CDMA ($2231) decode. Bits 1-0: colour depth code (0 = 8, 1 = 4, 2 = 2 bits
   per pixel; 3 is treated as 2). Bits 4-2: virtual bitmap width code, the
   bitmap being 1 << n characters wide (n above 5 is treated as 5). */
static uint32_t sa1_cc1DepthCode(Sa1* sa1) {
  uint32_t c = sa1->cdma & 0x3;
  return c > 2 ? 2 : c;
}

static uint32_t sa1_cc1WidthCode(Sa1* sa1) {
  uint32_t w = (sa1->cdma >> 2) & 0x7;
  return w > 5 ? 5 : w;
}

/* $2236 write while DCNT selects CC1 (DMAEN | CDEN | CDSEL): arm the S-CPU
   conversion window and raise the character-conversion flag SFR.5; the
   shared S-CPU line follows SIE.5 through the existing sa1_scpuIrqLine, and
   SIC.5 clears the flag. Nothing is converted until the S-CPU reads. */
static void sa1_cc1Arm(Sa1* sa1) {
  sa1->cc1Armed = true;
  sa1->cc1Arms++;
  sa1->sfr |= 0x20;
  sa1_updateScpuIrq(sa1);
  if(sa1_a4Once(sa1, SA1_A4ONCE_CC1ARM)) {
    printf("SA1 CC1 ARM %ubpp width %u sda=$%06X dda=$%04X sie=$%02X f=%u\n",
           (unsigned)(8u >> sa1_cc1DepthCode(sa1)), (unsigned)(1u << sa1_cc1WidthCode(sa1)),
           sa1->sda & 0xffffff, sa1->dda & 0x7ff, sa1->sie, sa1->snes->frames);
  }
}

/* $2231 write with bit7 while armed: the conversion window closes. */
static void sa1_cc1End(Sa1* sa1) {
  sa1->cc1Armed = false;
  sa1->cc1Ends++;
  if(sa1_a4Once(sa1, SA1_A4ONCE_CC1END)) {
    printf("SA1 CC1 END chars=%u f=%u\n", sa1->cc1Chars, sa1->snes->frames);
  }
}

/* Colour value of pixel (px, py) of one character of the packed bitmap whose
   top-left pixel sits at BW-RAM offset `base`, lines `pitch` bytes apart.
   Within a line, pixel px occupies the `bits` bits starting at bit position
   px * bits, counting from the least significant bit of the line's first
   byte upward (a pixel never straddles two bytes: 8 is a multiple of bits). */
static uint32_t sa1_cc1Pixel(Cart* cart, uint32_t base, uint32_t pitch, uint32_t bits,
                             uint32_t px, uint32_t py) {
  uint32_t bitPos = px * bits;
  uint32_t at = (base + py * pitch + bitPos / 8u) & (cart->ramSize - 1);
  return ((uint32_t)cart->ram[at] >> (bitPos % 8u)) & ((1u << bits) - 1u);
}

/* One S-CPU read of the BW-RAM window $6000-$7FFF while CC1 is armed. `off`
   is the BW-RAM offset the window maps (the address space of SDA). Every
   read is answered from the character buffer in I-RAM at DDA (11-bit wrap):
   byte (off mod character size). A read whose offset starts a character
   (off mod character size == 0) first converts that character from the
   packed bitmap at SDA into the buffer; any other read only returns the
   buffered byte.
     Packed bitmap: (1 << width code) characters per line, i.e. 8 << width
     code pixels per line, `bits` bits per pixel (sa1_cc1Pixel).
     Character index = ((off - SDA) mod BW-RAM size) / character size.
     SNES planar output (public tile format), built one destination byte at
     a time: byte d holds bit plane 2 * (d / 16) + (d mod 2) of pixel row
     (d mod 16) / 2, the leftmost pixel in bit 7.
   Conversion only READS BW-RAM (no write, battery not dirtied) and only
   writes the I-RAM buffer; it is instantaneous (PROVISIONAL timing). */
static uint8_t sa1_cc1Read(Sa1* sa1, uint32_t off) {
  Cart* cart = sa1->snes->cart;
  uint32_t bits = 8u >> sa1_cc1DepthCode(sa1);  /* 8, 4 or 2                */
  uint32_t charSize = 8u * bits;                /* 64, 32 or 16 bytes       */
  uint32_t buf = sa1->dda & 0x7ff;
  uint32_t pos = off & (charSize - 1);
  if(pos == 0 && cart->ram != NULL && cart->ramSize != 0) {
    uint32_t mask = cart->ramSize - 1;
    uint32_t wc = sa1_cc1WidthCode(sa1);
    uint32_t perLine = 1u << wc;                /* characters per line      */
    uint32_t pitch = perLine * bits;            /* packed bytes per line    */
    uint32_t ch = ((off - sa1->sda) & mask) / charSize;
    uint32_t base = sa1->sda + (ch / perLine) * 8u * pitch + (ch % perLine) * bits;
    uint32_t d, px;
    for(d = 0; d < charSize; d++) {
      uint32_t plane = 2u * (d / 16u) + (d & 1u);
      uint32_t line = (d % 16u) / 2u;
      uint8_t planarByte = 0;
      for(px = 0; px < 8; px++) {
        uint32_t colour = sa1_cc1Pixel(cart, base, pitch, bits, px, line);
        planarByte = (uint8_t)((planarByte << 1) | ((colour >> plane) & 1u));
      }
      sa1->iram[(buf + d) & 0x7ff] = planarByte;
    }
    sa1->cc1Chars++;
  }
  return sa1->iram[(buf + pos) & 0x7ff];
}

/* ------------------------------- character conversion type 2 (V1_C4 A7) -- */

/* A write of $2247 (half 0: BRF $2240-$2247) or $224F (half 8: $2248-$224F)
   while DCNT selects CC2 converts that half's 8 pixels -- one pixel per BRF
   byte, the colour in its low `bits` bits, the leftmost pixel first -- into
   one row of SNES planar character data in I-RAM. The destination is the
   character PAIR at DDA (DDA aligned down to two characters); rows 0-7 of the
   row count fill the first character, rows 8-15 the second; inside a
   character, row r's plane p byte sits at 16 * (p / 2) + (p % 2) + 2 * r
   (the public tile format, the same layout CC1 writes). Only the I-RAM buffer
   is written; the row count wraps at 16 and restarts when DCNT clears DMAEN. */
static void sa1_cc2Row(Sa1* sa1, uint32_t half) {
  uint32_t bits = 8u >> sa1_cc1DepthCode(sa1);       /* 8, 4 or 2 bit planes  */
  uint32_t charSize = 8u * bits;                      /* 64, 32 or 16 bytes    */
  const uint8_t* row = &sa1->brf[half & 8u];
  uint32_t at = (sa1->dda & 0x7ffu) & ~(2u * charSize - 1u);
  uint32_t p, x;
  if(sa1->cc2Line & 8u) at += charSize;
  at += (sa1->cc2Line & 7u) * 2u;
  for(p = 0; p < bits; p++) {
    uint8_t out = 0;
    for(x = 0; x < 8; x++) out = (uint8_t)((out << 1) | ((row[x] >> p) & 1u));
    sa1->iram[(at + 16u * (p >> 1) + (p & 1u)) & 0x7ff] = out;
  }
  sa1->cc2Line = (uint8_t)((sa1->cc2Line + 1u) & 15u);
  sa1->cc2Rows++;
  if(sa1_a7Once(sa1, SA1_A7ONCE_CC2))
    printf("SA1 CC2 FIRST ROW %ubpp dda=$%04X f=%u\n", (unsigned)bits, sa1->dda & 0x7ff, sa1->snes->frames);
}

/* ------------------------------------ variable-length bit reader (A7) ---- */

/* The bit reader's own bus: ROM (banks 00-3F/80-BF $8000-$FFFF, C0-FF),
   BW-RAM (the SA-1 $6000-$7FFF block, banks 40-4F), I-RAM ($0000-$07FF and
   $3000-$37FF of banks 00-3F/80-BF); anything else reads 0. No side effect,
   no cycle cost, no diagnostics counter. */
static uint8_t sa1_vbrRead(Sa1* sa1, uint32_t a) {
  uint8_t bank = (uint8_t)(a >> 16);
  uint16_t adr = (uint16_t)(a & 0xffff);
  uint8_t b = bank & 0x7f;
  if(bank >= 0xc0 || (b < 0x40 && adr >= 0x8000)) return sa1_readRom(sa1, bank, adr);
  if(b < 0x40) {
    if(adr < 0x0800) return sa1->iram[adr];
    if(adr >= 0x3000 && adr < 0x3800) return sa1->iram[adr & 0x7ff];
    if(adr >= 0x6000 && adr < 0x8000) return sa1_bwReadAt(sa1, ((uint32_t)sa1->bwBlockSa1 << 13) | (adr & 0x1fff));
    return 0;
  }
  if(b < 0x50) return sa1_bwReadAt(sa1, ((uint32_t)(b & 0x3) << 16) | adr);
  return 0;
}

/* The 16 bits starting at the bit cursor (bit `vbit` of the byte at VA),
   least significant bit first. */
static uint32_t sa1_vbrWindow(Sa1* sa1) {
  uint32_t v = (uint32_t)sa1_vbrRead(sa1, sa1->va & 0xffffff)
             | ((uint32_t)sa1_vbrRead(sa1, (sa1->va + 1) & 0xffffff) << 8)
             | ((uint32_t)sa1_vbrRead(sa1, (sa1->va + 2) & 0xffffff) << 16);
  if(sa1_a7Once(sa1, SA1_A7ONCE_VARBIT))
    printf("SA1 VARBIT FIRST READ va=$%06X bit=%u len=%u %s f=%u\n", sa1->va & 0xffffff, sa1->vbit,
           sa1->vbLen, sa1->vbAuto ? "auto" : "fixed", sa1->snes->frames);
  sa1->varbitReads++;
  return v >> sa1->vbit;
}

static void sa1_vbrAdvance(Sa1* sa1) {
  uint32_t b = (uint32_t)sa1->vbit + sa1->vbLen;
  sa1->va = (sa1->va + (b >> 3)) & 0xffffff;
  sa1->vbit = (uint8_t)(b & 7u);
}

/* ------------------------------------------------- H/V timer (A7) -------- */

/* The SA-1 timer counts master clocks since the last CTR ($2211) write (or
   the reset), independently of the SA-1 CPU's state, so a WAI waiting for the
   timer IRQ is woken. H/V mode: 1364 clocks per line (HCR = clocks / 4, the
   dot), 262 lines (NTSC; the consumer forces NTSC timing). Linear mode: an
   11-bit clock counter (HCR = bits 10-2) with a 9-bit carry counter (VCR).
   HEN matches HCR = HCNT on every line (every 2048 clocks in linear mode),
   VEN matches VCR = VCNT at HCR 0, both: that one point per period. A match
   latches CFR.6 (the SA-1 IRQ through CIE.6, cleared by CIC.6). Matches are
   evaluated over the interval since the previous evaluation, so none is
   missed between two scheduler calls; a match point exactly at the CTR write
   is not taken (the counter must advance to reach it). */
#define SA1_LINE_CLOCKS 1364u
#define SA1_FRAME_LINES 262u

static uint64_t sa1_matchesUpTo(uint64_t x, uint64_t off, uint64_t period) {
  return x < off ? 0 : (x - off) / period + 1;
}

/* the SA-1's own position on the master clock (it runs behind the S-CPU by its debt) */
static uint64_t sa1_now(Sa1* sa1) {
  uint64_t t = sa1->lastMaster;
  if(sa1->debt > 0 && (uint64_t)sa1->debt <= t) t -= (uint64_t)sa1->debt;
  return t;
}

void sa1_timerUpdate(Sa1* sa1) {
  uint64_t now = sa1->snes->cycles, a, b, off, period, h;
  uint32_t mode = sa1->tmc & 3u;
  if(now < sa1->timerSeen || now < sa1->timerBase) {   /* console reset rewound the clock */
    sa1->timerBase = now;
    sa1->timerSeen = now;
    return;
  }
  a = sa1->timerSeen - sa1->timerBase;
  b = now - sa1->timerBase;
  sa1->timerSeen = now;
  if(mode == 0 || b == a) return;
  h = (uint64_t)sa1->hcnt << 2;
  if(sa1->tmc & 0x80) {                                 /* linear */
    if(mode != 2 && h >= 2048u) return;
    if(mode == 1) { off = h; period = 2048u; }
    else { off = ((uint64_t)sa1->vcnt << 11) + (mode == 3 ? h : 0); period = 1u << 20; }
  } else {                                              /* H/V */
    if(mode != 2 && h >= SA1_LINE_CLOCKS) return;
    if(mode == 1) { off = h; period = SA1_LINE_CLOCKS; }
    else {
      if(sa1->vcnt >= SA1_FRAME_LINES) return;
      off = (uint64_t)sa1->vcnt * SA1_LINE_CLOCKS + (mode == 3 ? h : 0);
      period = (uint64_t)SA1_LINE_CLOCKS * SA1_FRAME_LINES;
    }
  }
  if(sa1_matchesUpTo(b, off, period) > sa1_matchesUpTo(a, off, period)) {
    sa1->cfr |= 0x40;
    sa1->timerIrqs++;
    if(sa1_a7Once(sa1, SA1_A7ONCE_TIMERIRQ))
      printf("SA1 TIMER FIRST MATCH tmc=$%02X h=%u v=%u cie=$%02X f=%u\n", sa1->tmc, sa1->hcnt, sa1->vcnt,
             sa1->cie, sa1->snes->frames);
    sa1_updateSa1Irq(sa1);
  }
}

/* $2302 read: latch both counters at the SA-1's position. */
static void sa1_timerLatch(Sa1* sa1) {
  uint64_t e = sa1_now(sa1);
  e = e >= sa1->timerBase ? e - sa1->timerBase : 0;
  if(sa1->tmc & 0x80) {
    sa1->hcr = (uint16_t)((e & 0x7ffu) >> 2);
    sa1->vcr = (uint16_t)((e >> 11) & 0x1ffu);
  } else {
    sa1->hcr = (uint16_t)((e % SA1_LINE_CLOCKS) >> 2);
    sa1->vcr = (uint16_t)((e / SA1_LINE_CLOCKS) % SA1_FRAME_LINES);
  }
}

/* ------------------------------------- I-RAM write protection (A7) ------- */

/* One enable bit per 256-byte I-RAM block for each CPU's writes; enforced
   once that CPU's register ($2229 S-CPU, $222A SA-1) has been written. */
static bool sa1_iramWriteAllowed(Sa1* sa1, uint16_t adr, int side) {
  uint8_t m = side == SA1_SIDE_SCPU ? sa1->siwp : sa1->ciwp;
  if(!sa1->iwpSet[side - 1]) return true;
  if((m >> ((adr >> 8) & 7u)) & 1u) return true;
  sa1->iwpRejects++;
  if(sa1_a7Once(sa1, SA1_A7ONCE_IWPREJ))
    printf("SA1 IRAM-WP REJECT $%04X by %s (wp=$%02X) f=%u\n", adr & 0x7ff, sa1_sideName(side), m, sa1->snes->frames);
  return false;
}

/* -------------------------------------------------------- arithmetic ----- */
#define SA1_IMPL_MATH SA1_CAP_MATH

/* Triggered by the MB high-byte write. Mode MCNT bits1-0: 0 signed multiply
   (32-bit product, MR bits 39-32 zero; MB cleared), 1 divide (signed
   dividend / unsigned divisor, remainder never negative, MR = remainder:16 |
   quotient:16; divisor 0 -> MR 0; MA and MB cleared), 2/3 cumulative
   (signed product added into the 40-bit MR; OF = bit 40 of the sum; MB
   cleared). */
void sa1_mathExec(Sa1* sa1) {
  int32_t a = (int16_t)sa1->ma;
  int32_t b = (int16_t)sa1->mb;
  if(sa1_once(sa1, SA1_ONCE_MATH)) printf("SA1 FIRST MATH mode %u\n", (unsigned)(sa1->mcnt & 3));
  switch(sa1->mcnt & 3) {
    case 0: {
      sa1->mr = (uint32_t)(a * b);
      sa1->mb = 0;
      sa1->diag.mathOps[0]++;
      break;
    }
    case 1: {
      int32_t div = (int32_t)sa1->mb;   /* unsigned 16-bit divisor */
      if(div == 0) {
        sa1->mr = 0;
      } else {
        int32_t rem = a % div;
        int32_t quo;
        if(rem < 0) rem += div;
        quo = (a - rem) / div;
        sa1->mr = ((uint64_t)(uint16_t)rem << 16) | (uint16_t)quo;
      }
      sa1->ma = 0;
      sa1->mb = 0;
      sa1->diag.mathOps[1]++;
      break;
    }
    default: {
      uint64_t sum = sa1->mr + (uint64_t)(int64_t)(a * b);
      sa1->of = (uint8_t)((sum >> 40) & 1);
      sa1->mr = sum & 0xffffffffffull;
      sa1->mb = 0;
      sa1->diag.mathOps[2]++;
      break;
    }
  }
}

/* ------------------------------------------------------------ registers -- */
#define SA1_IMPL_OWNERSHIP SA1_CAP_OWNERSHIP
#define SA1_IMPL_CTRL      SA1_CAP_CTRL
#define SA1_IMPL_STATUS    SA1_CAP_STATUS

/* Write ownership ($2200-$22FF). 0 = no register (writes have no effect). */
static int sa1_writeOwner(uint16_t adr) {
  if(adr <= 0x2208) return SA1_SIDE_SCPU;                 /* CCNT SIE SIC CRV CNV CIV */
  if(adr <= 0x2215) return SA1_SIDE_SA1;                  /* SCNT CIE CIC SNV SIV timer */
  if(adr >= 0x2220 && adr <= 0x2224) return SA1_SIDE_SCPU; /* MMC, BMAPS */
  if(adr == 0x2225 || adr == 0x2227 || adr == 0x222a) return SA1_SIDE_SA1; /* BMAP CBWE CIWP */
  if(adr == 0x2226 || adr == 0x2228 || adr == 0x2229) return SA1_SIDE_SCPU; /* SBWE BWPA SIWP */
  if(adr == 0x2230) return SA1_SIDE_SA1;                  /* DCNT */
  if(adr >= 0x2231 && adr <= 0x2237) return SA1_SIDE_SCPU | SA1_SIDE_SA1; /* CDMA SDA DDA */
  if(adr == 0x2238 || adr == 0x2239 || adr == 0x223f) return SA1_SIDE_SA1; /* DTC BBF */
  if(adr >= 0x2240 && adr <= 0x224f) return SA1_SIDE_SA1; /* BRF */
  if(adr >= 0x2250 && adr <= 0x2254) return SA1_SIDE_SA1; /* MCNT MA MB */
  if(adr >= 0x2258 && adr <= 0x225b) return SA1_SIDE_SA1; /* VBD VDA */
  return 0;
}

/* Read ownership ($2300-$23FF). $2200-$22FF are write-only (0). */
static int sa1_readOwner(uint16_t adr) {
  if(adr == 0x2300 || adr == 0x230e) return SA1_SIDE_SCPU;  /* SFR, VC */
  if(adr >= 0x2301 && adr <= 0x230d) return SA1_SIDE_SA1;   /* CFR HCR VCR MR OF VDP */
  return 0;
}

static uint8_t sa1_regRead(Sa1* sa1, uint16_t adr, int side, uint8_t busOpen) {
  int own = sa1_readOwner(adr);
  if(own == 0) return busOpen;  /* write-only or unmapped: never fabricated */
  if(!(own & side)) {
    sa1->diag.xsideReads++;
    sa1->diag.once |= SA1_ONCE_XSIDE_R;   /* A2/A3 Sa1Diag semantics kept */
    if(sa1_firstTouch(sa1->xsideSeenR[side - 1], adr)) printf("SA1 XSIDE R $%04X by %s\n", adr, sa1_sideName(side));
    /* V1_C4 A7: the register is not on this CPU's bus -- open bus, as on
       hardware (diagnostic only; A4 failed closed here). */
    return busOpen;
  }
  switch(adr) {
    case 0x2300: return (uint8_t)((sa1->sfr & 0xa0) | (sa1->scnt & 0x5f));
    case 0x2301: return (uint8_t)((sa1->cfr & 0xf0) | (sa1->ccnt & 0x0f));
    case 0x2306: case 0x2307: case 0x2308: case 0x2309: case 0x230a:
      return (uint8_t)(sa1->mr >> (8 * (adr - 0x2306)));
    case 0x230b: return sa1->of ? 0x80 : 0x00;
    case 0x2302:                                          /* SA-1: HCR low, latches both */
      sa1_timerLatch(sa1);
      return (uint8_t)(sa1->hcr & 0xff);
    case 0x2303: return (uint8_t)(sa1->hcr >> 8);
    case 0x2304: return (uint8_t)(sa1->vcr & 0xff);
    case 0x2305: return (uint8_t)(sa1->vcr >> 8);
    case 0x230c: return (uint8_t)(sa1_vbrWindow(sa1) & 0xff);   /* SA-1: VDP low  */
    case 0x230d: {                                              /* SA-1: VDP high */
      uint32_t v = sa1_vbrWindow(sa1);
      if(sa1->vbAuto) sa1_vbrAdvance(sa1);
      return (uint8_t)((v >> 8) & 0xff);
    }
    default:                                              /* S-CPU: $230E VC  */
      if(sa1_a7Once(sa1, SA1_A7ONCE_VC)) printf("SA1 VERSION READ ($23, provisional) f=%u\n", sa1->snes->frames);
      return 0x23;
  }
}

/* $2200 CCNT (S-CPU): bit7 IRQ request to the SA-1 (sets CFR.7), bit6 RDYB
   (SA-1 wait), bit5 RESB (SA-1 held in reset; 1 -> 0 releases it with a
   fresh reset sequence that fetches the current CRV), bit4 NMI request
   (sets CFR.4), bits3-0 message to the SA-1 (CFR low nibble). */
static void sa1_writeCcnt(Sa1* sa1, uint8_t val) {
  uint8_t old = sa1->ccnt;
  sa1->diag.ccntWrites++;
  if(sa1_once(sa1, SA1_ONCE_CCNT)) printf("SA1 FIRST CCNT $%02X\n", val);
  if((old ^ val) & 0x0f) sa1->diag.msgToSa1++;
  sa1->ccnt = val & 0x6f;
  if((old & 0x20) && !(val & 0x20)) {
    cpu_reset(sa1->cpu, true);
    sa1->lastMaster = sa1->snes->cycles;
    sa1->debt = 0;
    sa1->diag.resetReleases++;
    if(sa1_once(sa1, SA1_ONCE_RELEASE)) printf("SA1 RESET RELEASED crv=$%04X\n", sa1->crv);
  }
  if(val & 0x80) { sa1->cfr |= 0x80; sa1->diag.irqToSa1Req++; }
  if(val & 0x10) { sa1->cfr |= 0x10; sa1->diag.nmiToSa1Req++; }
  /* re-drives the IRQ level (also after cpu_reset cleared it) + NMI edge */
  sa1_updateSa1Irq(sa1);
}

/* $2209 SCNT (SA-1): bit7 IRQ request to the S-CPU (sets SFR.7), bit6 SIV
   select, bit4 SNV select, bits3-0 message to the S-CPU (SFR low nibble). */
static void sa1_writeScnt(Sa1* sa1, uint8_t val) {
  sa1->diag.scntWrites++;
  if((sa1->scnt ^ val) & 0x0f) sa1->diag.msgToScpu++;
  sa1->scnt = val & 0x5f;
  if(val & 0x80) {
    sa1->sfr |= 0x80;
    sa1->diag.irqToScpuReq++;
    if(sa1_once(sa1, SA1_ONCE_IRQ_SCPU)) printf("SA1 FIRST IRQ->SCPU (SIE $%02X)\n", sa1->sie);
  }
  sa1_updateScpuIrq(sa1);
}

static void sa1_regWrite(Sa1* sa1, uint16_t adr, uint8_t val, int side) {
  int own = sa1_writeOwner(adr);
  if(own == 0) return;          /* no register here: no effect */
  if(!(own & side)) {
    sa1->diag.xsideWrites++;
    sa1->diag.once |= SA1_ONCE_XSIDE_W;   /* A2/A3 Sa1Diag semantics kept */
    if(sa1_firstTouch(sa1->xsideSeenW[side - 1], adr)) printf("SA1 XSIDE W $%04X by %s\n", adr, sa1_sideName(side));
    return;   /* V1_C4 A7: not on this CPU's bus -- no effect, as on hardware (A4 failed closed) */
  }
  sa1->regRaw[adr & 0xff] = val;
  switch(adr) {
    case 0x2200: sa1_writeCcnt(sa1, val); return;
    case 0x2201:                        /* bit5 = CC1 flag IRQ enable (A4) */
      sa1->sie = val & 0xa0;
      sa1_updateScpuIrq(sa1);
      return;
    case 0x2202:
      sa1->sfr &= (uint8_t)~(val & 0xa0);
      sa1_updateScpuIrq(sa1);
      return;
    case 0x2203: sa1->crv = (uint16_t)((sa1->crv & 0xff00) | val);        return;
    case 0x2204: sa1->crv = (uint16_t)((sa1->crv & 0x00ff) | (val << 8)); return;
    case 0x2205: sa1->cnv = (uint16_t)((sa1->cnv & 0xff00) | val);        return;
    case 0x2206: sa1->cnv = (uint16_t)((sa1->cnv & 0x00ff) | (val << 8)); return;
    case 0x2207: sa1->civ = (uint16_t)((sa1->civ & 0xff00) | val);        return;
    case 0x2208: sa1->civ = (uint16_t)((sa1->civ & 0x00ff) | (val << 8)); return;
    case 0x2209: sa1_writeScnt(sa1, val); return;
    case 0x220a:                        /* bit6 = timer IRQ enable (V1_C4 A7: implemented) */
      sa1->cie = val & 0xf0;
      sa1_updateSa1Irq(sa1);
      return;
    case 0x220b:
      sa1->cfr &= (uint8_t)~(val & 0xf0);
      sa1_updateSa1Irq(sa1);
      return;
    case 0x220c: sa1->snv = (uint16_t)((sa1->snv & 0xff00) | val);        return;
    case 0x220d: sa1->snv = (uint16_t)((sa1->snv & 0x00ff) | (val << 8)); return;
    case 0x220e: sa1->siv = (uint16_t)((sa1->siv & 0xff00) | val);        return;
    case 0x220f: sa1->siv = (uint16_t)((sa1->siv & 0x00ff) | (val << 8)); return;
    case 0x2220: case 0x2221: case 0x2222: case 0x2223:
      sa1->mmcBank[adr - 0x2220] = val;
      return;
    case 0x2224: sa1->bwBlockScpu = val & 0x7; return;
    case 0x2225:
      sa1->bwBlockSa1 = val & 0x7f;
      sa1->bwBitmapSelected = (val & 0x80) != 0;
      /* A5: the $6000-$7FFF projection is implemented -- selecting it is a
         neutral one-time diagnostic, never UNIMPL */
      if(sa1->bwBitmapSelected && sa1_a4Once(sa1, SA1_A5ONCE_BMSELECT))
        printf("SA1 BITMAP SELECT $2225=$%02X f=%u\n", val, sa1->snes->frames);
      return;
    case 0x2226: sa1->sbwe = val & 0x80; return;
    case 0x2227: sa1->cbwe = val & 0x80; return;
    case 0x2228: sa1->bwpa = val & 0x0f; return;
    case 0x2229: case 0x222a:           /* V1_C4 A7: SIWP / CIWP, enforced from now on */
      if(adr == 0x2229) { sa1->siwp = val; sa1->iwpSet[0] = true; }
      else              { sa1->ciwp = val; sa1->iwpSet[1] = true; }
      if(val != 0xff && sa1_a7Once(sa1, SA1_A7ONCE_IWP))
        printf("SA1 IRAM-WP $%04X=$%02X by %s f=%u\n", adr, val, sa1_sideName(side), sa1->snes->frames);
      return;
    case 0x2230:
      sa1->dcnt = val;
      /* CC1 (A4) and CC2 (V1_C4 A7) are implemented. DMAEN clear restarts the
         CC2 row count. */
      if(!(val & 0x80)) sa1->cc2Line = 0;
      return;
    case 0x2231:
      sa1->cdma = val;
      if((val & 0x80) && sa1->cc1Armed) sa1_cc1End(sa1);
      return;
    case 0x2232: sa1->sda = (sa1->sda & 0xffff00) | val;                    return;
    case 0x2233: sa1->sda = (sa1->sda & 0xff00ff) | ((uint32_t)val << 8);   return;
    case 0x2234: sa1->sda = (sa1->sda & 0x00ffff) | ((uint32_t)val << 16);  return;
    case 0x2235: sa1->dda = (sa1->dda & 0xffff00) | val;                    return;
    case 0x2236:
      sa1->dda = (sa1->dda & 0xff00ff) | ((uint32_t)val << 8);
      if((sa1->dcnt & 0xa4) == 0x80) sa1_dmaNormal(sa1);             /* to I-RAM */
      else if((sa1->dcnt & 0xb0) == 0xb0) sa1_cc1Arm(sa1);           /* CC1 */
      return;
    case 0x2237:
      sa1->dda = (sa1->dda & 0x00ffff) | ((uint32_t)val << 16);
      if((sa1->dcnt & 0xa4) == 0x84) sa1_dmaNormal(sa1);             /* to BW-RAM */
      return;
    case 0x2238: sa1->dtc = (uint16_t)((sa1->dtc & 0xff00) | val);        return;
    case 0x2239: sa1->dtc = (uint16_t)((sa1->dtc & 0x00ff) | (val << 8)); return;
    case 0x223f:
      /* A5: projection format (bit7 = 2 bpp); a neutral one-time diagnostic */
      sa1->bitmap2bpp = (val & 0x80) != 0;
      if(sa1_a4Once(sa1, SA1_A5ONCE_BMFORMAT))
        printf("SA1 BITMAP FORMAT %uBPP $223F=$%02X f=%u\n", sa1->bitmap2bpp ? 2u : 4u, val, sa1->snes->frames);
      return;
    case 0x2250:
      sa1->mcnt = val & 0x3;
      if(val & 0x2) sa1->mr = 0;
      return;
    case 0x2251: sa1->ma = (uint16_t)((sa1->ma & 0xff00) | val);        return;
    case 0x2252: sa1->ma = (uint16_t)((sa1->ma & 0x00ff) | (val << 8)); return;
    case 0x2253: sa1->mb = (uint16_t)((sa1->mb & 0xff00) | val);        return;
    case 0x2254:
      sa1->mb = (uint16_t)((sa1->mb & 0x00ff) | (val << 8));
      sa1_mathExec(sa1);
      return;
    case 0x2258:                        /* VBD: bit7 auto-increment, bits 3-0 length (0 = 16) */
      sa1->vbAuto = (val & 0x80) != 0;
      sa1->vbLen = (uint8_t)((val & 0x0f) ? (val & 0x0f) : 16);
      if(!sa1->vbAuto) sa1_vbrAdvance(sa1);   /* fixed mode: the write advances the cursor */
      return;
    case 0x2259: sa1->va = (sa1->va & 0xffff00) | val;                    return;
    case 0x225a: sa1->va = (sa1->va & 0xff00ff) | ((uint32_t)val << 8);   return;
    case 0x225b: sa1->va = (sa1->va & 0x00ffff) | ((uint32_t)val << 16); sa1->vbit = 0; return;
    default:
      if(adr >= 0x2210 && adr <= 0x2215) {   /* V1_C4 A7: the timer */
        sa1_timerUpdate(sa1);                /* matches up to now count under the old settings */
        if(sa1_a7Once(sa1, SA1_A7ONCE_TIMER) && adr == 0x2210 && (val & 3))
          printf("SA1 TIMER TMC=$%02X f=%u\n", val, sa1->snes->frames);
        switch(adr) {
          case 0x2210: sa1->tmc = val & 0x83; break;
          case 0x2211: sa1->timerBase = sa1_now(sa1); sa1->timerSeen = sa1->timerBase; break;   /* CTR: restart */
          case 0x2212: sa1->hcnt = (uint16_t)((sa1->hcnt & 0x100) | val); break;
          case 0x2213: sa1->hcnt = (uint16_t)((sa1->hcnt & 0x0ff) | ((val & 1u) << 8)); break;
          case 0x2214: sa1->vcnt = (uint16_t)((sa1->vcnt & 0x100) | val); break;
          default:     sa1->vcnt = (uint16_t)((sa1->vcnt & 0x0ff) | ((val & 1u) << 8)); break;
        }
      } else if(adr >= 0x2240 && adr <= 0x224f) {   /* V1_C4 A7: the CC2 bitmap register file */
        sa1->brf[adr & 15] = val;
        if((sa1->dcnt & 0xb0) == 0xa0 && (adr & 7) == 7) sa1_cc2Row(sa1, adr & 8);
      }
      return;
  }
}

/* --------------------------------------------------- S-CPU side (cart) --- */
#define SA1_IMPL_VECTORS SA1_CAP_VECTORS

uint8_t sa1_scpuRead(Sa1* sa1, uint8_t bank, uint16_t adr) {
  uint8_t b = bank & 0x7f;
  if(b < 0x40) {
    /* snes.c already consumed WRAM (<0x2000), the B-bus ($2100-$21FF) and
       the $4xxx internal/DMA registers before the cart sees the access. */
    if(adr >= 0x2200 && adr < 0x2400) return sa1_regRead(sa1, adr, SA1_SIDE_SCPU, sa1->snes->openBus);
    if(adr >= 0x3000 && adr < 0x3800) return sa1->iram[adr & 0x7ff];
    if(adr >= 0x6000 && adr < 0x8000) {
      uint32_t off = ((uint32_t)sa1->bwBlockScpu << 13) | (adr & 0x1fff);
      if(sa1->cc1Armed) return sa1_cc1Read(sa1, off);   /* A4: CC1 window */
      return sa1_bwReadAt(sa1, off);
    }
    if(adr >= 0x8000) {
      /* S-CPU vector substitution (bank 00 only): SNV for the native NMI
         vector when SCNT.4, SIV for the native IRQ vector when SCNT.6. */
      if(bank == 0x00 && adr >= 0xffea && adr <= 0xffef) {
        if((sa1->scnt & 0x10) && (adr == 0xffea || adr == 0xffeb)) {
          if(adr == 0xffea) {
            sa1->diag.snvUsed++;
            if(sa1_once(sa1, SA1_ONCE_SNV)) printf("SA1 FIRST SNV $%04X\n", sa1->snv);
            return (uint8_t)(sa1->snv & 0xff);
          }
          return (uint8_t)(sa1->snv >> 8);
        }
        if((sa1->scnt & 0x40) && (adr == 0xffee || adr == 0xffef)) {
          if(adr == 0xffee) {
            sa1->diag.sivUsed++;
            if(sa1_once(sa1, SA1_ONCE_SIV)) printf("SA1 FIRST SIV $%04X\n", sa1->siv);
            return (uint8_t)(sa1->siv & 0xff);
          }
          return (uint8_t)(sa1->siv >> 8);
        }
      }
      return sa1_readRom(sa1, bank, adr);
    }
    return sa1->snes->openBus;
  }
  if(bank >= 0xc0) return sa1_readRom(sa1, bank, adr);
  if(b >= 0x40 && b < 0x50) {
    /* V1_C4 A7 (CC1-WIN): while CC1 is armed the S-CPU's BW-RAM reads
       through banks $40-$4F take the same conversion path as the
       $6000-$7FFF window (the character index comes from the BW-RAM offset
       relative to SDA in both cases). A4 failed closed here. */
    if(sa1->cc1Armed) {
      if(sa1_a7Once(sa1, SA1_A7ONCE_CC1WIN))
        printf("SA1 CC1 BANK WINDOW FIRST $%02X:%04X f=%u\n", bank, adr, sa1->snes->frames);
      return sa1_cc1Read(sa1, ((uint32_t)(b & 0x3) << 16) | adr);
    }
    return sa1_bwReadAt(sa1, ((uint32_t)(b & 0x3) << 16) | adr);
  }
  return sa1->snes->openBus; /* banks 50-7D (incl. the 60-6F bitmap area): unmapped */
}

void sa1_scpuWrite(Sa1* sa1, uint8_t bank, uint16_t adr, uint8_t val) {
  uint8_t b = bank & 0x7f;
  if(bank == 0x7e || bank == 0x7f) return; /* WRAM: snes.c owns it */
  if(b < 0x40) {
    if(adr >= 0x2200 && adr < 0x2400) { sa1_regWrite(sa1, adr, val, SA1_SIDE_SCPU); return; }
    if(adr >= 0x3000 && adr < 0x3800) {
      if(sa1_iramWriteAllowed(sa1, adr, SA1_SIDE_SCPU)) sa1->iram[adr & 0x7ff] = val;   /* V1_C4 A7: SIWP */
      return;
    }
    if(adr >= 0x6000 && adr < 0x8000) {
      sa1_bwWriteAt(sa1, ((uint32_t)sa1->bwBlockScpu << 13) | (adr & 0x1fff), val, SA1_SIDE_SCPU);
      return;
    }
    return; /* ROM / open areas: writes dropped */
  }
  if(bank >= 0xc0) return; /* ROM */
  if(b >= 0x40 && b < 0x50) {
    sa1_bwWriteAt(sa1, ((uint32_t)(b & 0x3) << 16) | adr, val, SA1_SIDE_SCPU);
    return;
  }
}

/* ----------------------------------------------------- SA-1 CPU bus ------ */

/* SA-1 cycle cost of one bus access (PROVISIONAL model): BW-RAM (banks
   40-6F and the $6000-$7FFF window) 2 SA-1 cycles, everything else 1. */
static uint32_t sa1_accessCost(uint32_t adr) {
  uint8_t bank = (uint8_t)(adr >> 16);
  uint16_t a = (uint16_t)(adr & 0xffff);
  if(bank < 0xc0 && (bank & 0x7f) >= 0x40 && (bank & 0x7f) < 0x70) return 2;
  if((bank & 0x7f) < 0x40 && a >= 0x6000 && a < 0x8000) return 2;
  return 1;
}

static uint8_t sa1_busRead(Sa1* sa1, uint32_t fulladr) {
  uint8_t bank = (uint8_t)(fulladr >> 16);
  uint16_t adr = (uint16_t)(fulladr & 0xffff);
  uint8_t b = bank & 0x7f;
  if(bank == 0x7e || bank == 0x7f) return sa1->openBus; /* no WRAM on SA-1 */
  if(b < 0x40) {
    if(adr < 0x0800) return sa1->iram[adr];
    if(adr >= 0x2200 && adr < 0x2400) return sa1_regRead(sa1, adr, SA1_SIDE_SA1, sa1->openBus);
    if(adr >= 0x3000 && adr < 0x3800) return sa1->iram[adr & 0x7ff];
    if(adr >= 0x6000 && adr < 0x8000) {
      if(sa1->bwBitmapSelected) return sa1_bitmapRead(sa1, fulladr, adr);   /* A5: projection */
      return sa1_bwReadAt(sa1, ((uint32_t)sa1->bwBlockSa1 << 13) | (adr & 0x1fff));
    }
    if(adr >= 0x8000) {
      /* SA-1 CPU vectors come from registers, not ROM: CRV (reset), CNV
         (NMI), CIV (IRQ), at the native addresses the Cpu fetches. */
      if(bank == 0x00 && adr >= 0xffea) {
        switch(adr) {
          case 0xffea:
            sa1->diag.sa1NmiTaken++;
            if(sa1_once(sa1, SA1_ONCE_CNV)) printf("SA1 FIRST NMI (CNV $%04X)\n", sa1->cnv);
            return (uint8_t)(sa1->cnv & 0xff);
          case 0xffeb: return (uint8_t)(sa1->cnv >> 8);
          case 0xffee:
            sa1->diag.sa1IrqTaken++;
            if(sa1_once(sa1, SA1_ONCE_CIV)) printf("SA1 FIRST IRQ (CIV $%04X)\n", sa1->civ);
            return (uint8_t)(sa1->civ & 0xff);
          case 0xffef: return (uint8_t)(sa1->civ >> 8);
          case 0xfffc: return (uint8_t)(sa1->crv & 0xff);
          case 0xfffd: return (uint8_t)(sa1->crv >> 8);
          default: break;
        }
      }
      return sa1_readRom(sa1, bank, adr);
    }
    return sa1->openBus;
  }
  if(bank >= 0xc0) return sa1_readRom(sa1, bank, adr);
  if(b >= 0x40 && b < 0x50) {
    return sa1_bwReadAt(sa1, ((uint32_t)(b & 0x3) << 16) | adr);
  }
  if(sa1_bitmapBank(fulladr)) return sa1_bitmapRead(sa1, fulladr, adr);   /* A6: bank view */
  return sa1->openBus;
}

uint8_t sa1_cpuRead(void* mem, uint32_t adr) {
  Sa1* sa1 = (Sa1*)mem;
  uint8_t val;
  sa1->cycles += sa1_accessCost(adr & 0xffffff);
  val = sa1_busRead(sa1, adr & 0xffffff);
  sa1->openBus = val;
  return val;
}

void sa1_cpuWrite(void* mem, uint32_t adr, uint8_t val) {
  Sa1* sa1 = (Sa1*)mem;
  uint8_t bank = (uint8_t)((adr >> 16) & 0xff);
  uint16_t a = (uint16_t)(adr & 0xffff);
  uint8_t b = bank & 0x7f;
  sa1->cycles += sa1_accessCost(adr & 0xffffff);
  sa1->openBus = val;
  if(bank == 0x7e || bank == 0x7f) return;
  if(b < 0x40) {
    if(a < 0x0800) { if(sa1_iramWriteAllowed(sa1, a, SA1_SIDE_SA1)) sa1->iram[a] = val; return; }   /* V1_C4 A7: CIWP */
    if(a >= 0x2200 && a < 0x2400) { sa1_regWrite(sa1, a, val, SA1_SIDE_SA1); return; }
    if(a >= 0x3000 && a < 0x3800) { if(sa1_iramWriteAllowed(sa1, a, SA1_SIDE_SA1)) sa1->iram[a & 0x7ff] = val; return; }
    if(a >= 0x6000 && a < 0x8000) {
      if(sa1->bwBitmapSelected) {
        sa1_bitmapWrite(sa1, adr & 0xffffff, a, val);   /* A5: projection */
        return;
      }
      sa1_bwWriteAt(sa1, ((uint32_t)sa1->bwBlockSa1 << 13) | (a & 0x1fff), val, SA1_SIDE_SA1);
      return;
    }
    return;
  }
  if(bank >= 0xc0) return;
  if(b >= 0x40 && b < 0x50) {
    sa1_bwWriteAt(sa1, ((uint32_t)(b & 0x3) << 16) | a, val, SA1_SIDE_SA1);
    return;
  }
  if(sa1_bitmapBank(adr & 0xffffff)) sa1_bitmapWrite(sa1, adr & 0xffffff, a, val);   /* A6: bank view */
}

void sa1_cpuIdle(void* mem, bool waiting) {
  Sa1* sa1 = (Sa1*)mem;
  (void)waiting;
  sa1->cycles += 1;
}

/* ---------------------------------------------------------- scheduler ---- */
#define SA1_IMPL_SCHED SA1_CAP_SCHED

static void sa1_milestone(Sa1* sa1) {
  Sa1Diag* d = &sa1->diag;
  uint32_t f = sa1->snes->frames;
  if(d->milestone >= 5 || f < sa1_milestoneFrames[d->milestone]) return;
  while(d->milestone < 5 && f >= sa1_milestoneFrames[d->milestone]) d->milestone++;
  printf("SA1 DIAG f=%u ops=%llu vbl=%llu run=%llu wait=%llu held=%llu rel=%u "
         "irqC=%u/%u nmiC=%u/%u irqS=%u siv=%u snv=%u dma=%u/%llu bad=%u "
         "math=%u/%u/%u bwS=%u/%u bwC=%u/%u xs=%u/%u cap=%u/%u mx=%u unimpl=0x%03X\n",
         f, (unsigned long long)d->ops, (unsigned long long)d->opsInVblank,
         (unsigned long long)d->callsRunning, (unsigned long long)d->callsWaiting,
         (unsigned long long)d->callsHeld, d->resetReleases,
         d->irqToSa1Req, d->sa1IrqTaken, d->nmiToSa1Req, d->sa1NmiTaken,
         d->irqToScpuReq, d->sivUsed, d->snvUsed,
         d->dmaCount, (unsigned long long)d->dmaBytes, d->dmaInvalid,
         d->mathOps[0], d->mathOps[1], d->mathOps[2],
         d->bwScpuAccepted, d->bwScpuRejected, d->bwSa1Accepted, d->bwSa1Rejected,
         d->xsideWrites, d->xsideReads, d->schedCaps, d->schedZero, d->maxCallOps, sa1->unimpl);
}

/* Deterministic cycle-debt catch-up. The SA-1 owes the master clocks the
   S-CPU advanced since the previous call; each SA-1 cycle repays 2. A held
   (RESB/RDYB), stopped (STP) or idle-waiting (WAI with no IRQ/NMI able to
   wake it) SA-1 accumulates nothing, so no burst follows a halt. */
void sa1_run(Sa1* sa1) {
  Snes* snes = sa1->snes;
  Cpu* cpu = sa1->cpu;
  uint64_t now = snes->cycles;
  uint32_t n = 0;
  if(now < sa1->lastMaster) sa1->lastMaster = now; /* console reset rewound */
  sa1->debt += (int64_t)(now - sa1->lastMaster);
  sa1->lastMaster = now;
  sa1_milestone(sa1);
  sa1_timerUpdate(sa1);   /* V1_C4 A7: the timer runs on the master clock, also while the SA-1 is held or waiting */
  if(sa1->ccnt & 0x60) {
    sa1->debt = 0;
    sa1->diag.callsHeld++;
    return;
  }
  if(cpu->stopped || (cpu->waiting && !cpu->irqWanted && !cpu->nmiWanted)) {
    sa1->debt = 0;
    sa1->diag.callsWaiting++;
    return;
  }
  sa1->diag.callsRunning++;
  while(sa1->debt > 0) {
    uint64_t before;
    if(n >= SA1_SCHED_CAP) {
      sa1->diag.schedCaps++;
      if(sa1_once(sa1, SA1_ONCE_CAP)) printf("SA1 SCHED CAP (%u opcodes in one call)\n", n);
      sa1->debt = 0;
      break;
    }
    if(!(sa1->diag.once & SA1_ONCE_FIRST_OP) && !cpu->resetWanted) {
      sa1->diag.once |= SA1_ONCE_FIRST_OP;
      printf("SA1 FIRST OPCODE %02X:%04X\n", cpu->k, cpu->pc);
    }
    before = sa1->cycles;
    cpu_runOpcode(cpu);
    n++;
    if(sa1->cycles == before) {
      sa1->diag.schedZero++;
      if(sa1_once(sa1, SA1_ONCE_ZERO)) printf("SA1 SCHED ZERO-PROGRESS\n");
      sa1->debt = 0;
      break;
    }
    sa1->debt -= (int64_t)((sa1->cycles - before) * 2);
    sa1->diag.ops++;
    if(snes->inVblank) sa1->diag.opsInVblank++;
    if((sa1->ccnt & 0x60) || cpu->stopped ||
       (cpu->waiting && !cpu->irqWanted && !cpu->nmiWanted)) {
      sa1->debt = 0;
      break;
    }
  }
  if(n > sa1->diag.maxCallOps) sa1->diag.maxCallOps = n;
}

/* --------------------------------------------- activation capability ---- */

/* Every bit is contributed by the section that implements it (the
   SA1_IMPL_* definitions above). Missing any -> activation refused. */
uint32_t sa1_capabilities(void) {
  return SA1_IMPL_SCHED | SA1_IMPL_CTRL | SA1_IMPL_IRQ_S2C | SA1_IMPL_NMI_S2C |
         SA1_IMPL_IRQ_C2S | SA1_IMPL_VECTORS | SA1_IMPL_DMA | SA1_IMPL_MATH |
         SA1_IMPL_BWWP | SA1_IMPL_STATUS | SA1_IMPL_OWNERSHIP;
}

bool sa1_activation_ready(void) {
  return (sa1_capabilities() & SA1_CAP_A2_REQUIRED) == SA1_CAP_A2_REQUIRED;
}

/* -------------------------------------------------------- A1 test step --- */

void sa1_testStep(Sa1* sa1) {
  cpu_runOpcode(sa1->cpu);
  sa1->testSteps++;
}
