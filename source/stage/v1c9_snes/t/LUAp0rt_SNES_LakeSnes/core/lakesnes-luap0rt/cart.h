
#ifndef CART_H
#define CART_H

#include <stdint.h>
#include <stdbool.h>

typedef struct Cart Cart;
typedef struct Sa1 Sa1; /* SNES-C1-A1: SA-1 chip context (sa1.h) */

#include "snes.h"
#include "statehandler.h"

/* SNES-C1-A1: the SA-1 LoROM cartridge type. Types 1-3 (LoROM/HiROM/
   ExHiROM) keep their historical behavior byte-for-byte. */
#define CART_TYPE_SA1LOROM 4

struct Cart {
  Snes* snes;
  uint8_t type;
  bool ownsRom;

  uint8_t* rom;
  uint32_t romSize;
  uint8_t* ram;
  uint32_t ramSize;
  bool batteryDirty;
  uint8_t ramStorage[0x20000];
  /* SNES-C1-A1: non-NULL only for CART_TYPE_SA1LOROM; owned by the cart
     (created at load, reset with cart_reset, freed with the cart). */
  Sa1* sa1;
  /* SNES-C1-A2: cart_runChip invocations since the last load (routing
     evidence: stays 0 for every ordinary cartridge). */
  uint32_t chipRuns;
};

// TODO: how to handle reset & load?

Cart* cart_init(Snes* snes);
void cart_free(Cart* cart);
void cart_reset(Cart* cart); // will reset special chips etc, general reading is set up in load
bool cart_handleTypeState(Cart* cart, StateHandler* sh);
void cart_handleState(Cart* cart, StateHandler* sh);
void cart_load(Cart* cart, int type, uint8_t* rom, int romSize, int ramSize); // loads rom, sets up ram buffer
void cart_load_owned(Cart* cart, int type, uint8_t* rom, int romSize, int ramSize); // takes ownership of rom buffer
bool cart_handleBattery(Cart* cart, bool save, uint8_t* data, int* size); // saves/loads ram
uint8_t cart_read(Cart* cart, uint8_t bank, uint16_t adr);
void cart_write(Cart* cart, uint8_t bank, uint16_t adr, uint8_t val);
/* SNES-C1-A2: enhancement-chip execution after each S-CPU opcode (snes.c
   calls it for CART_TYPE_SA1LOROM only), and the chip's contribution to the
   shared S-CPU IRQ line (false for every ordinary cartridge). */
void cart_runChip(Cart* cart);
bool cart_irqLine(Cart* cart);
/* V1_C4: the ordinary maps (baseType 1 LoROM / 2 HiROM / 3 ExHiROM) for chip boards (chips.c). */
uint8_t cart_readBase(Cart* cart, int baseType, uint8_t bank, uint16_t adr);
void cart_writeBase(Cart* cart, int baseType, uint8_t bank, uint16_t adr, uint8_t val);
/* V1_C4: a chip board may substitute a DMA channel's A-bus bytes (S-DD1); NULL for every other cartridge. */
const uint8_t* cart_dmaBegin(Cart* cart, int ch, uint8_t bank, uint16_t adr, uint16_t size, bool fixed, bool fromB);

#endif
