
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "snes.h"
#include "cart.h"
#include "ppu.h"
#include "dsp.h"
#include "statehandler.h"
#include "chip_detect.h" /* LUAp0rt C0: CartHeader + the single-source header scan */
#include "sa1.h"         /* LUAp0rt C1-A1: SA-1 cart representation */
#include "chips.h"       /* LUAp0rt V1_C4: the snes9x2010 chip boards */

static const int stateVersion = 2;
static const int runtimeRomBufferLimit = 8 * 1024 * 1024;
/*
1: initial version
2: change snes->cycles/syncCycle to uint64
*/

/* LUAp0rt C0: the CartHeader struct, readHeader() and the candidate scan
 * moved VERBATIM to chip_detect.c/.h so snes_loadRom and enhancement-chip
 * identification share ONE scoring implementation. */

bool snes_loadRom(Snes* snes, const uint8_t* data, int length) {
  uint8_t* romData = (uint8_t*) data;
  // if smaller than smallest possible, don't load
  if(length < 0x8000) {
    printf("Failed to load rom: rom to small (%d bytes)\n", length);
    return false;
  }
  // check headers (LUAp0rt C0: scan + scoring delegated to chip_detect.c,
  // the verbatim relocation of the historical block below)
  CartHeader headers[6];
  int used = snes_chipScanHeaders(data, length, headers);
  if(used & 1) {
    // odd-numbered ones are for headered roms
    memmove(romData, romData + 0x200, length - 0x200);
    length -= 0x200;
  }
  // check if we can load it
  if(headers[used].cartType > 3) {
    printf("Failed to load rom: unsupported type (%d)\n", headers[used].cartType);
    return false;
  }
  // expand to a power of 2
  int newLength = 0x8000;
  while(true) {
    if(length <= newLength) {
      break;
    }
    newLength *= 2;
  }
  if(newLength > runtimeRomBufferLimit) {
    printf("Failed to load rom: expanded size too large (%d bytes)\n", newLength);
    return false;
  }
  int test = 1;
  int currentLength = length;
  while(currentLength != newLength) {
    if(currentLength & test) {
      memcpy(romData + currentLength, romData + currentLength - test, test);
      currentLength += test;
    }
    test *= 2;
  }
  // load it
  const char* typeNames[4] = {"(none)", "LoROM", "HiROM", "ExHiROM"};
  printf("Loaded %s rom (%s)\n", typeNames[headers[used].cartType], headers[used].pal ? "PAL" : "NTSC");
  printf("\"%s\"\n", headers[used].name);
  int bankSize = used >= 2 ? 0x10000 : 0x8000; // 0, 1: LoROM, else HiROM
  printf(
    "%s banks: %d, ramsize: %d\n",
    bankSize == 0x8000 ? "32K" : "64K", newLength / bankSize, headers[used].chips > 0 ? headers[used].ramSize : 0
  );
  /* LUAp0rt C1-A1: SA-1 cart representation. Identification reuses the same
     single-source scan (chip_detect); mapping selection is a hardware fact,
     while continue/refuse POLICY stays in the adapter layer -- under the
     C1-A1 policy the consumer still REFUSES SA-1 before ever reaching this
     function, so this path serves the host test harness and later C1 rungs. */
  int loadType = headers[used].cartType;
  int loadRam = headers[used].chips > 0 ? (int)headers[used].ramSize : 0;
  SnesChipInfo ci;
  bool chipBoard = false;
  {
    bool known = snes_chipIdentify(romData, currentLength, &ci);
    if(known && ci.chip != SNES_CHIP_SA1 && chips_supported(ci.chip)) {
      /* V1_C4: a snes9x2010 chip board; chips_load sizes its RAM and battery */
      loadType = chips_cartType(ci.chip, headers[used].cartType);
      if(ci.chip == SNES_CHIP_GSU) loadRam = 0;   /* the Super FX glue sizes its own RAM and battery */
      else {
        uint8_t c = headers[used].chips;            /* RAM only when the chip nibble says so (no 1 KiB default) */
        if(!(c == 1 || c == 2 || c == 4 || c == 5 || c == 6 || c == 9 || c == 10)) loadRam = 0;
      }
      chipBoard = true;
      printf("Chip board: %s ident 0x%04X\n", snes_chipName(ci.chip), ci.ident);
    } else if(known && ci.chip == SNES_CHIP_SA1) {
      if(headers[used].cartType != 1) {
        printf("Failed to load rom: SA1 cartridge without a LoROM header (type %d)\n",
               headers[used].cartType);
        return false;
      }
      /* BW-RAM size safety: NEVER silently clamp an SA-1 battery requirement.
         An oversized request is a deterministic load failure. */
      if(loadRam > 0x20000) {
        printf("Failed to load rom: SA1 BW-RAM %d exceeds backing capacity %d -- load refused\n",
               loadRam, 0x20000);
        return false;
      }
      loadType = CART_TYPE_SA1LOROM;
      printf("SA1 LoROM cart: ident 0x%04X, BW-RAM %d\n", ci.ident, loadRam);
    }
  }
  cart_load_owned(snes->cart, loadType, romData, newLength, loadRam);
  if(chipBoard && !chips_load(snes, &ci, &headers[used])) {
    printf("Failed to load rom: %s board setup failed\n", snes_chipName(ci.chip));
    return false;
  }
  if(loadType == CART_TYPE_SA1LOROM) {
    snes->cart->sa1 = sa1_init(snes);
    if(snes->cart->sa1 == NULL) {
      printf("Failed to load rom: SA1 context allocation failed\n");
      return false;
    }
  }
  snes_reset(snes, true); // reset after loading
  snes->palTiming = headers[used].pal; // set region
  return true;
}

void snes_setButtonState(Snes* snes, int player, int button, bool pressed) {
  // set key in controller
  if(player == 1) {
    if(pressed) {
      snes->input1->currentState |= 1 << button;
    } else {
      snes->input1->currentState &= ~(1 << button);
    }
  } else {
    if(pressed) {
      snes->input2->currentState |= 1 << button;
    } else {
      snes->input2->currentState &= ~(1 << button);
    }
  }
}

void snes_setPixelFormat(Snes* snes, int pixelFormat) {
  // pixelFormatXRGB, pixelFormatRGBX (default: pixelFormatRGBX)
  ppu_setPixelOutputFormat(snes->ppu, (pixelFormat) ? ppu_pixelOutputFormatBGRX : ppu_pixelOutputFormatXBGR);
}

void snes_setPixels(Snes* snes, uint8_t* pixelData) {
  // size is 4 (rgba) * 512 (w) * 480 (h)
  ppu_putPixels(snes->ppu, pixelData);
}

void snes_setSamples(Snes* snes, int16_t* sampleData, int samplesPerFrame) {
  // size is 2 (int16) * 2 (stereo) * samplesPerFrame
  // sets samples in the sampleData
  dsp_getSamples(snes->apu->dsp, sampleData, samplesPerFrame);
}

int snes_saveBattery(Snes* snes, uint8_t* data) {
  int size = 0;
  cart_handleBattery(snes->cart, true, data, &size);
  return size;
}

bool snes_loadBattery(Snes* snes, uint8_t* data, int size) {
  return cart_handleBattery(snes->cart, false, data, &size);
}

int snes_saveState(Snes* snes, uint8_t* data) {
  StateHandler* sh = sh_init(true, NULL, 0);
  uint32_t id = 0x4653534c; // 'LSSF' LakeSnes State File
  uint32_t version = stateVersion;
  sh_handleInts(sh, &id, &version, &version, NULL); // second version to be overridden by length
  cart_handleTypeState(snes->cart, sh);
  // save data
  snes_handleState(snes, sh);
  // store
  sh_placeInt(sh, 8, sh->offset);
  if(data != NULL) memcpy(data, sh->data, sh->offset);
  int size = sh->offset;
  sh_free(sh);
  return size;
}

bool snes_loadState(Snes* snes, uint8_t* data, int size) {
  StateHandler* sh = sh_init(false, data, size);
  uint32_t id = 0, version = 0, length = 0;
  sh_handleInts(sh, &id, &version, &length, NULL);
  bool cartMatch = cart_handleTypeState(snes->cart, sh);
  if(id != 0x4653534c || version != stateVersion || length != size || !cartMatch) {
    sh_free(sh);
    return false;
  }
  // load data
  snes_handleState(snes, sh);
  // finish
  sh_free(sh);
  return true;
}

/* readHeader() moved VERBATIM to chip_detect.c (LUAp0rt C0, single-source scan). */
