/* LUAp0rt V1_C4 -- chips.h: the snes9x2010 enhancement chips (s9x/) inside the LakeSnes core.
 * Claude Opus 5.5, 2026-11-30. This glue is LUAp0rt project code; the chip implementations it drives are snes9x2010
 * code under the snes9x licence (s9x/SNES9X_LICENSE.txt). SA-1 is NOT here: it is the project's own sa1.c.
 *
 * One cartridge, so at most one chip, per session. chips_load() runs after cart_load_owned() and owns every chip
 * allocation (from the consumer arena through malloc); chips_free() releases it. The S-CPU bus of a chip cartridge goes
 * through chips_read()/chips_write(); chips_run() is called by snes.c after every S-CPU opcode (as SA-1's cart_runChip)
 * and advances the chip on the master clock; chips_irqLine() is the chip's share of the shared S-CPU IRQ line. */
#ifndef CHIPS_H
#define CHIPS_H

#include <stdint.h>
#include <stdbool.h>

#include "snes.h"
#include "cart.h"
#include "chip_detect.h"

/* Cartridge types for the chip boards (cart.c dispatch). 1-3 ordinary, 4 SA-1 (sa1.c). */
#define CART_TYPE_GSU       5   /* Super FX / GSU-1 / GSU-2: LoROM board, work RAM $70-$71 */
#define CART_TYPE_CHIP_LO   6   /* a LoROM board with a chip window (DSP, Cx4, OBC1, ST01x): ordinary LoROM map outside it */
#define CART_TYPE_CHIP_HI   7   /* a HiROM board with a chip window (DSP-1 HiROM, ...): ordinary HiROM map outside it */
#define CART_TYPE_SDD1      8   /* S-DD1: LoROM + HiROM + four MMC 1 MiB windows at $C0-$FF; DMA decompression */
#define CART_TYPE_CHIPS_FIRST CART_TYPE_GSU

typedef struct ChipsDiag {
  int      chip;            /* SNES_CHIP_* of the loaded board (0 = none)              */
  uint64_t lines;           /* chip scanline slices advanced                           */
  uint64_t execs;           /* slices in which the chip executed                       */
  uint32_t irqRaised, irqCleared;
  uint32_t batteryBytes;    /* the battery-backed part of the board RAM (0 = none)     */
  uint32_t workRamBytes;    /* the chip's work RAM                                     */
  uint32_t allocBytes;      /* everything chips_load allocated                         */
} ChipsDiag;

/* True when the chip is compiled in AND activated (the policy override asks this). */
bool chips_supported(int chip);
/* The cart type a supported chip's board loads as (0 = not handled here); headerType is the header's own mapping
   (1 LoROM / 2 HiROM / 3 ExHiROM), which decides LoROM vs HiROM chip boards. */
int  chips_cartType(int chip, int headerType);
/* After cart_load_owned(): build the chip context. false = load refused (nothing left allocated). */
bool chips_load(Snes* snes, const SnesChipInfo* ci, const CartHeader* hdr);
void chips_free(Cart* cart);
void chips_reset(Cart* cart);
uint8_t chips_read(Cart* cart, uint8_t bank, uint16_t adr);
void chips_write(Cart* cart, uint8_t bank, uint16_t adr, uint8_t val);
void chips_run(Cart* cart);
bool chips_irqLine(Cart* cart);
const ChipsDiag* chips_diag(void);
/* DMA: before channel ch transfers, the board may substitute the A-bus bytes (S-DD1 decompression). NULL = no. */
const uint8_t* chips_dmaBegin(Cart* cart, int ch, uint8_t bank, uint16_t adr, uint16_t size, bool fixed, bool fromB);

#endif
