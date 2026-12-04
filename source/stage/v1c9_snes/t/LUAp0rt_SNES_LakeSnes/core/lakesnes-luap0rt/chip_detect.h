/* LUAp0rt SNES core fork -- chip_detect.h  (LUAPORT-NEW file, SNES-C0)
 *
 * Pure enhancement-chip identification over a raw cartridge image. This file
 * owns the SINGLE header-scoring implementation: snes_other.c's historical
 * readHeader() + candidate scan moved here VERBATIM (snes_loadRom delegates),
 * so load-time mapping selection and chip identification can never diverge.
 *
 * Identification facts are NSRT-compatible: ident = ($FFD6 << 8) | $FFD5 at
 * the winning header location, with four secondary discriminators
 * (DSP-3 maker $FFDA == 0xB2; ST010/ST011 split on $FFD7 == 0x09; DSP-4 on
 * $FFD5 == 0x30 under type 0x03; v3-header GSU RAM via $FFDA == 0x33).
 * Everything here is a pure function of the buffer: no allocation, no Snes
 * instance, no platform calls -- host-testable as-is. */
#ifndef CHIP_DETECT_H
#define CHIP_DETECT_H

#include <stdint.h>
#include <stdbool.h>

/* The cartridge header view, exactly as snes_other.c historically parsed it. */
typedef struct CartHeader {
  // normal header
  uint8_t headerVersion; // 1, 2, 3
  char name[22]; // $ffc0-$ffd4 (max 21 bytes + \0), $ffd4=$00: header V2
  uint8_t speed; // $ffd5.7-4 (always 2 or 3)
  uint8_t type; // $ffd5.3-0
  uint8_t coprocessor; // $ffd6.7-4
  uint8_t chips; // $ffd6.3-0
  uint32_t romSize; // $ffd7 (0x400 << x)
  uint32_t ramSize; // $ffd8 (0x400 << x)
  uint8_t region; // $ffd9 (also NTSC/PAL)
  uint8_t maker; // $ffda ($33: header V3)
  uint8_t version; // $ffdb
  uint16_t checksumComplement; // $ffdc,$ffdd
  uint16_t checksum; // $ffde,$ffdf
  // v2/v3 (v2 only exCoprocessor)
  char makerCode[3]; // $ffb0,$ffb1: (2 chars + \0)
  char gameCode[5]; // $ffb2-$ffb5: (4 chars + \0)
  uint32_t flashSize; // $ffbc (0x400 << x)
  uint32_t exRamSize; // $ffbd (0x400 << x) (used for GSU?)
  uint8_t specialVersion; // $ffbe
  uint8_t exCoprocessor; // $ffbf (if coprocessor = $f)
  // calculated stuff
  int16_t score; // score for header, to see which mapping is most likely
  bool pal; // if this is a rom for PAL regions instead of NTSC
  uint8_t cartType; // calculated type
} CartHeader;

/* Enhancement-chip identities (C0 baseline: identification only; nothing
 * executes). Order is part of the on-wire debug encoding -- append only. */
enum {
  SNES_CHIP_NONE = 0,
  SNES_CHIP_DSP1,        /* DSP-1 / DSP-1B (header-indistinguishable)       */
  SNES_CHIP_DSP2,
  SNES_CHIP_DSP3,
  SNES_CHIP_DSP4,
  SNES_CHIP_GSU,         /* Super FX / GSU1 / GSU2                          */
  SNES_CHIP_SA1,
  SNES_CHIP_SDD1,
  SNES_CHIP_SPC7110,
  SNES_CHIP_SPC7110_RTC,
  SNES_CHIP_SRTC,
  SNES_CHIP_OBC1,
  SNES_CHIP_ST010,
  SNES_CHIP_ST011,
  SNES_CHIP_ST018,
  SNES_CHIP_CX4,
  SNES_CHIP_UNKNOWN,     /* recognized-as-coprocessor but not in the table  */
  SNES_CHIP_ID_COUNT
};

typedef struct SnesChipInfo {
  int      chip;        /* SNES_CHIP_*                                      */
  uint16_t ident;       /* ($FFD6 << 8) | $FFD5 at the winning location     */
  uint32_t headerLoc;   /* absolute offset of the winning header base       */
  uint8_t  cartType;    /* 1 LoROM / 2 HiROM / 3 ExHiROM (location-derived) */
  uint8_t  headered;    /* 1 = 512-byte copier header precedes the image    */
  int16_t  score;       /* the winning header's score                       */
} SnesChipInfo;

/* The six candidate header locations, index-compatible with the historical
 * snes_loadRom scan (odd indices are the +512 copier-header variants). */
uint32_t snes_chipHeaderLocation(int index);

/* VERBATIM relocations of snes_other.c's readHeader() and candidate scan.
 * snes_chipScanHeaders fills headers[6] and returns the winning index
 * (the historical `used`, 0 when nothing scores above zero). */
void snes_chipReadHeader(const uint8_t* data, int length, int location, CartHeader* header);
int  snes_chipScanHeaders(const uint8_t* data, int length, CartHeader* headers);

/* Pure identification: scans, decodes the identification bytes at the winning
 * location, never touches the buffer. Returns false only for length < 0x8000
 * (the core's own minimum; info is zeroed with chip = SNES_CHIP_NONE). */
bool snes_chipIdentify(const uint8_t* data, int length, SnesChipInfo* out);

/* Static display name for a chip id ("NONE", "SA-1", "UNKNOWN", ...). */
const char* snes_chipName(int chip);

#endif
