"""V1_C4 SNES: add the S-DD1 board to chips.c / chips.h (applied once; every anchor must occur exactly once)."""
import os

base = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tree", "LUAp0rt_SNES_LakeSnes", "core", "lakesnes-luap0rt")


def edit(name, pairs):
    p = os.path.join(base, name)
    s = open(p, encoding="utf-8").read()
    for old, new in pairs:
        assert s.count(old) == 1, (name, s.count(old), old[:70])
        s = s.replace(old, new)
    open(p, "w", encoding="utf-8", newline="\n").write(s)
    print("edited", name)


edit("chips.h", [
    ("#define CART_TYPE_CHIPS_FIRST CART_TYPE_GSU",
     "#define CART_TYPE_SDD1      8   /* S-DD1: LoROM + HiROM + four MMC 1 MiB windows at $C0-$FF; DMA decompression */\n"
     "#define CART_TYPE_CHIPS_FIRST CART_TYPE_GSU"),
    ("const ChipsDiag* chips_diag(void);",
     "const ChipsDiag* chips_diag(void);\n"
     "/* DMA: before channel ch transfers, the board may substitute the A-bus bytes (S-DD1 decompression). NULL = no. */\n"
     "const uint8_t* chips_dmaBegin(Cart* cart, int ch, uint8_t bank, uint16_t adr, uint16_t size, bool fixed, bool fromB);"),
])

SDD1 = r'''/* =================================================================== S-DD1 == */

/* snes9x2010 Map_SDD1LoROMMap + the S-DD1 DMA path (ppu.c): 00-3F/80-BF:8000-FFFF LoROM, 40-7F linear 64 KiB banks,
   C0-FF four 1 MiB windows (C0-CF, D0-DF, E0-EF, F0-FF) selected by $4804-$4807 (bits 0-3), 70-7F:0000-7FFF the
   LoROM SRAM (header RAM). $4800 (enable) / $4801 (run) arm DMA channels: a channel whose bit is set in both, with a
   FIXED A address in banks >= $C0, streams SDD1_decompress output instead of the raw ROM bytes; that channel's run bit
   is cleared. The compressed input is first copied (128 KiB window, wrapping at the ROM end) so the decompressor can
   never read outside the ROM. */
#define SDD1_IN_WINDOW 0x20000u
static uint32_t sdd1_offset(Cart* cart, uint8_t bank, uint16_t adr) {
  uint32_t page = Memory.FillRAM[0x4804 + ((bank - 0xc0) >> 4)] & 0x0fu;
  return ((page << 20) | ((uint32_t)(bank & 0x0f) << 16) | adr) & (cart->romSize - 1);
}

static void sdd1_resetRegs(void) {
  int i;
  memset(&Memory.FillRAM[0x4800], 0, 4);
  for(i = 0; i < 4; i++) Memory.FillRAM[0x4804 + i] = (uint8_t)i;   /* as S9xResetSDD1 */
}

static bool sdd1_load(Snes* snes) {
  g.fillRam = malloc(0x8000u);
  g.image = malloc(SDD1_IN_WINDOW);
  g.chipRam = malloc(0x10000u);                         /* the decode buffer: one DMA is at most 64 KiB */
  if(g.fillRam == NULL || g.image == NULL || g.chipRam == NULL) return false;
  memset(g.fillRam, 0, 0x8000u);
  memset(&Settings, 0, sizeof Settings);
  memset(&Memory, 0, sizeof Memory);
  Settings.SDD1 = TRUE;
  Memory.FillRAM = g.fillRam;
  sdd1_resetRegs();
  g.d.batteryBytes = snes->cart->ramSize;
  g.d.allocBytes = 0x8000u + SDD1_IN_WINDOW + 0x10000u;
  printf("SNES CHIPS: S-DD1 board, ROM %u B, RAM %u B\n", snes->cart->romSize, snes->cart->ramSize);
  return true;
}

static uint8_t sdd1_read(Cart* cart, uint8_t bank, uint16_t adr) {
  uint8_t b = bank & 0x7f;
  if(b < 0x40) {
    if(adr >= 0x4800 && adr < 0x4808) return Memory.FillRAM[adr];
    if(adr >= 0x8000) return cart->rom[(((uint32_t)b << 15) | (adr & 0x7fff)) & (cart->romSize - 1)];
    return cart->snes->openBus;
  }
  if(bank >= 0x70 && bank < 0x80 && adr < 0x8000) {
    if(cart->ramSize == 0) return cart->snes->openBus;
    return cart->ram[(((uint32_t)(bank & 0xf) << 15) | adr) & (cart->ramSize - 1)];
  }
  if(bank >= 0xc0) return cart->rom[sdd1_offset(cart, bank, adr)];
  return cart->rom[((((uint32_t)b & 0x3f) << 16) | adr) & (cart->romSize - 1)];
}

static void sdd1_write(Cart* cart, uint8_t bank, uint16_t adr, uint8_t val) {
  uint8_t b = bank & 0x7f;
  if(b < 0x40 && adr >= 0x4800 && adr < 0x4808) { Memory.FillRAM[adr] = val; return; }
  if(bank >= 0x70 && bank < 0x80 && adr < 0x8000 && cart->ramSize) {
    uint32_t i = (((uint32_t)(bank & 0xf) << 15) | adr) & (cart->ramSize - 1);
    if(cart->ram[i] != val) { cart->ram[i] = val; cart->batteryDirty = true; }
  }
}

const uint8_t* chips_dmaBegin(Cart* cart, int ch, uint8_t bank, uint16_t adr, uint16_t size, bool fixed, bool fromB) {
  uint32_t off, n, len, done = 0;
  if(g.chip != SNES_CHIP_SDD1 || fromB || !fixed || bank < 0xc0) return NULL;
  if(!(Memory.FillRAM[0x4800] & Memory.FillRAM[0x4801] & (1u << ch))) return NULL;
  off = sdd1_offset(cart, bank, adr);
  while(done < SDD1_IN_WINDOW) {
    n = cart->romSize - off;
    if(n > SDD1_IN_WINDOW - done) n = SDD1_IN_WINDOW - done;
    memcpy(g.image + done, cart->rom + off, n);
    done += n;
    off = 0;
  }
  len = size ? size : 0x10000u;
  SDD1_decompress(g.chipRam, g.image, (int)len);
  Memory.FillRAM[0x4801] &= (uint8_t)~(1u << ch);
  g.d.execs++;
  return g.chipRam;
}

/* ================================================================== dispatch == */'''

edit("chips.c", [
    ('#include "s9x/memmap.h"\n', '#include "s9x/memmap.h"\n#include "s9x/sdd1emu.h"\n'),
    ("    case SNES_CHIP_ST010: case SNES_CHIP_ST011:\n      return true;",
     "    case SNES_CHIP_ST010: case SNES_CHIP_ST011:\n    case SNES_CHIP_SDD1:\n      return true;"),
    ("    case SNES_CHIP_ST010: case SNES_CHIP_ST011: return CART_TYPE_CHIP_LO;",
     "    case SNES_CHIP_ST010: case SNES_CHIP_ST011: return CART_TYPE_CHIP_LO;\n    case SNES_CHIP_SDD1: return CART_TYPE_SDD1;"),
    ("/* ================================================================== dispatch == */", SDD1),
    ("    case SNES_CHIP_ST010: case SNES_CHIP_ST011:\n      if(seta_load(snes, ci->chip)) return true;\n      break;",
     "    case SNES_CHIP_ST010: case SNES_CHIP_ST011:\n      if(seta_load(snes, ci->chip)) return true;\n      break;\n"
     "    case SNES_CHIP_SDD1:\n      if(sdd1_load(snes)) return true;\n      break;"),
    ("  } else if(g.chip == SNES_CHIP_OBC1) {\n    S9xResetOBC1();\n  }",
     "  } else if(g.chip == SNES_CHIP_OBC1) {\n    S9xResetOBC1();\n  } else if(g.chip == SNES_CHIP_SDD1) {\n    sdd1_resetRegs();\n  }"),
    ("  if(g.chip == SNES_CHIP_ST010 || g.chip == SNES_CHIP_ST011) {\n    if(seta_window(bank, adr)) return S9xGetSetaDSP(",
     "  if(g.chip == SNES_CHIP_SDD1) return sdd1_read(cart, bank, adr);\n"
     "  if(g.chip == SNES_CHIP_ST010 || g.chip == SNES_CHIP_ST011) {\n    if(seta_window(bank, adr)) return S9xGetSetaDSP("),
    ("  if(g.chip == SNES_CHIP_ST010 || g.chip == SNES_CHIP_ST011) {\n    if(seta_window(bank, adr)) { S9xSetSetaDSP(",
     "  if(g.chip == SNES_CHIP_SDD1) { sdd1_write(cart, bank, adr, val); return; }\n"
     "  if(g.chip == SNES_CHIP_ST010 || g.chip == SNES_CHIP_ST011) {\n    if(seta_window(bank, adr)) { S9xSetSetaDSP("),
])
