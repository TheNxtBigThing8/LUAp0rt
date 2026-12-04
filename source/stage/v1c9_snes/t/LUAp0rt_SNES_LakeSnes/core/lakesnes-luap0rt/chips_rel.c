/* LUAp0rt V1_C4R -- chips_rel.c: the RELEASE glue between the LakeSnes core and the GPL-compatible enhancement-chip
 * cores in fbn/ (FBNeo's SNES driver, MIT, elzo_d and dink; its Super FX derived from ares, ISC). Claude Opus 5.5,
 * 2026-11-30. LUAp0rt project code; the Super FX board-RAM sizing below follows FBNeo's snes_other.cpp (MIT).
 *
 * Same interface as chips.c (chips.h). chips.c + s9x/ (snes9x2010, non-commercial licence) build only the PRIVATE
 * development image; the release image links this file instead (chip_units_release.txt), so it carries no snes9x code.
 *
 *   Super FX (GSU-1 / GSU-2)  fbn/gsu.c: the whole cartridge bus of the board (registers, ROM, RAM windows) is the
 *                             core's own snes_gsu_cart_read/write; it runs on the master clock after every S-CPU opcode.
 *                             Board RAM = the cart's 128 KiB ramStorage (64 KiB visible to a GSU-1 board, 128 KiB to
 *                             GSU-2). Battery as in chips.c: only when the header's chip nibble says so; its change is
 *                             detected by a checksum once per frame of master clock.
 *   Cx4                       fbn/cx4.c (an HG51B core; its data ROM is the computed table of fbn/cx4_rom_table.h, no
 *                             firmware): 00-3F/80-BF:6000-7FFF; everything else is the ordinary LoROM map.
 * DSP-1..4, ST010/011, OBC1, S-DD1 are not in this glue yet (V1_C4_HANDOFF.md section 8): the release image refuses
 * them (-723) through chips_supported(). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chips.h"
#include "snes.h"
#include "cart.h"
#include "cpu.h"
#include "fbn/gsu.h"
#include "fbn/cx4.h"

#define FRAME_CLOCKS (1364u * 262u)

static struct {
  Snes*    snes;
  int      chip;
  int      baseType;
  bool     irq;
  uint64_t lastMaster, frameDebt;
  uint32_t battSum;
  ChipsDiag d;
} g;

/* ---- the shared S-CPU IRQ line (the PPU's line-IRQ stays ORed in, as in chips.c) ---- */
void luaport_chip_irq(int source, int set) {
  (void)source;
  if(set && !g.irq) g.d.irqRaised++;
  if(!set && g.irq) g.d.irqCleared++;
  g.irq = set != 0;
  if(g.snes) cpu_setIrq(g.snes->cpu, g.snes->inIrq || g.irq);
}
bool chips_irqLine(Cart* cart) { (void)cart; return g.chip != 0 && g.irq; }
const ChipsDiag* chips_diag(void) { return &g.d; }

bool chips_supported(int chip) { return chip == SNES_CHIP_GSU || chip == SNES_CHIP_CX4; }

int chips_cartType(int chip, int headerType) {
  (void)headerType;
  switch(chip) {
    case SNES_CHIP_GSU: return CART_TYPE_GSU;
    case SNES_CHIP_CX4: return CART_TYPE_CHIP_LO;
    default: return 0;
  }
}

static uint32_t fnv32(const uint8_t* p, uint32_t n) {
  uint32_t h = 0x811c9dc5u, i;
  for(i = 0; i < n; i++) { h ^= p[i]; h *= 0x01000193u; }
  return h;
}
static bool batteryNibble(uint8_t chips) {
  return chips == 0x2 || chips == 0x5 || chips == 0x6 || chips == 0x9 || chips == 0xa;
}

/* FBNeo snes_other.cpp: the GSU-2 titles (128 KiB) and the GSU-1 titles (64 KiB); otherwise $FFBD, then the ROM size. */
static uint32_t gsu_ramSize(const CartHeader* hdr, uint32_t romSize) {
  static const char* const gsu2[] = { "YOSSY'S ISLAND", "YOSHI'S ISLAND", "STAR FOX 2", "DOOM", "FX SKIING NINTENDO 96" };
  static const char* const gsu1[] = { "STAR WING", "STAR FOX", "STUNT RACE FX", "VORTEX", "DIRT TRAX FX", "DIRT RACER", "POWERSLIDE" };
  char name[22]; int i, n;
  uint32_t r = 0;
  memcpy(name, hdr->name, sizeof name); name[21] = 0;
  for(n = (int)strlen(name); n > 0 && name[n - 1] == ' '; n--) name[n - 1] = 0;
  for(i = 0; i < 5; i++) if(!strcmp(name, gsu2[i])) r = 0x20000;
  for(i = 0; i < 7; i++) if(!strcmp(name, gsu1[i])) r = 0x10000;
  if(r == 0) r = hdr->exRamSize;
  if(r < 0x10000 || r > 0x20000) r = romSize > 0x200000u ? 0x20000 : 0x10000;
  return r;
}

static bool gsu_load(Snes* snes, const CartHeader* hdr) {
  Cart* cart = snes->cart;
  uint32_t ram, battery = 0;
  if(cart->romSize == 0) return false;
  ram = gsu_ramSize(hdr, cart->romSize);
  memset(cart->ramStorage, 0, sizeof cart->ramStorage);
  if(batteryNibble(hdr->chips)) {
    battery = (hdr->maker == 0x33 && hdr->exRamSize) ? hdr->exRamSize : 0x8000u;
    if(battery > ram) battery = ram;
  }
  cart->ram = cart->ramStorage;
  cart->ramSize = battery;
  cart->batteryDirty = false;
  snes_gsu_init(snes, cart->rom, (INT32)cart->romSize, cart->ramStorage, (INT32)ram, ram > 0x10000 ? SNES_GSU_2 : SNES_GSU_1, 21440000u);
  snes_gsu_reset();
  g.d.workRamBytes = ram;
  g.d.batteryBytes = battery;
  g.d.allocBytes = 0;
  g.battSum = battery ? fnv32(cart->ramStorage, battery) : 0;
  printf("SNES CHIPS: Super FX board (FBNeo/ares core, GSU-%d), ROM %u B, work RAM %u B, battery %u B\n",
         ram > 0x10000 ? 2 : 1, cart->romSize, ram, battery);
  return true;
}

static bool cx4_load(Snes* snes) {
  cx4_init(snes);
  cx4_reset();
  g.d.batteryBytes = snes->cart->ramSize;
  printf("SNES CHIPS: Cx4 board (FBNeo core, computed data ROM), ROM %u B, RAM %u B\n", snes->cart->romSize, snes->cart->ramSize);
  return true;
}

static bool cx4_window(uint8_t bank, uint16_t adr) { return (bank & 0x7f) < 0x40 && adr >= 0x6000 && adr < 0x8000; }

bool chips_load(Snes* snes, const SnesChipInfo* ci, const CartHeader* hdr) {
  chips_free(snes->cart);
  memset(&g, 0, sizeof g);
  g.snes = snes;
  g.chip = ci->chip;
  g.baseType = hdr->cartType;
  g.d.chip = ci->chip;
  g.lastMaster = snes->cycles;
  if(ci->chip == SNES_CHIP_GSU && gsu_load(snes, hdr)) return true;
  if(ci->chip == SNES_CHIP_CX4 && cx4_load(snes)) return true;
  printf("SNES CHIPS: %s board could not be set up -- load refused\n", snes_chipName(ci->chip));
  chips_free(snes->cart);
  return false;
}

void chips_free(Cart* cart) {
  (void)cart;
  if(g.chip == SNES_CHIP_GSU) snes_gsu_exit();
  g.chip = 0;
  g.irq = false;
}

void chips_reset(Cart* cart) {
  if(g.chip == 0) return;
  g.irq = false;
  g.lastMaster = cart->snes->cycles;
  g.frameDebt = 0;
  if(g.chip == SNES_CHIP_GSU) snes_gsu_reset();
  else if(g.chip == SNES_CHIP_CX4) cx4_reset();
}

uint8_t chips_read(Cart* cart, uint8_t bank, uint16_t adr) {
  if(g.chip == SNES_CHIP_GSU) return snes_gsu_cart_read(((uint32_t)bank << 16) | adr);
  if(g.chip == SNES_CHIP_CX4) return cx4_window(bank, adr) ? cx4_read(adr) : cart_readBase(cart, g.baseType, bank, adr);
  return cart->snes->openBus;
}

void chips_write(Cart* cart, uint8_t bank, uint16_t adr, uint8_t val) {
  if(g.chip == SNES_CHIP_GSU) { snes_gsu_cart_write(((uint32_t)bank << 16) | adr, val); return; }
  if(g.chip == SNES_CHIP_CX4) {
    if(cx4_window(bank, adr)) cx4_write(adr, val);
    else cart_writeBase(cart, g.baseType, bank, adr, val);
  }
}

/* After every S-CPU opcode: the cores catch up with the master clock themselves; once per frame of master clock the
   Super FX battery region is checked for change (the GSU writes its RAM directly). */
void chips_run(Cart* cart) {
  uint64_t now = cart->snes->cycles;
  if(g.chip == 0) return;
  if(now < g.lastMaster) g.lastMaster = now;           /* console reset rewound the clock */
  g.frameDebt += now - g.lastMaster;
  g.lastMaster = now;
  if(g.chip == SNES_CHIP_GSU) {
    snes_gsu_run();
    if(g.frameDebt >= FRAME_CLOCKS) {
      g.frameDebt = 0;
      g.d.lines++;
      if(cart->ramSize) {
        uint32_t s = fnv32(cart->ramStorage, cart->ramSize);
        if(s != g.battSum) { g.battSum = s; cart->batteryDirty = true; }
      }
    }
  } else if(g.chip == SNES_CHIP_CX4) {
    cx4_run();
  }
}

const uint8_t* chips_dmaBegin(Cart* cart, int ch, uint8_t bank, uint16_t adr, uint16_t size, bool fixed, bool fromB) {
  (void)cart; (void)ch; (void)bank; (void)adr; (void)size; (void)fixed; (void)fromB;
  return NULL;
}
