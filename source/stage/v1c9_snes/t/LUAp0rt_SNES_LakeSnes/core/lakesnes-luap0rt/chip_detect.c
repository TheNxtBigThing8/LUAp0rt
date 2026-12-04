/* LUAp0rt SNES core fork -- chip_detect.c  (LUAPORT-NEW file, SNES-C0)
 *
 * Section 1 below is snes_other.c's historical readHeader() and candidate
 * scan, moved here VERBATIM (names aside) so header scoring stays single-
 * sourced between snes_loadRom and chip identification. Section 2 is the
 * NSRT-compatible identification decode (pure, allocation-free). */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "chip_detect.h"

static const uint32_t kHeaderLoc[6] = {
  0x7fc0, 0x81c0, 0xffc0, 0x101c0, 0x40ffc0, 0x4101c0
};

uint32_t snes_chipHeaderLocation(int index) {
  if(index < 0 || index > 5) return 0;
  return kHeaderLoc[index];
}

/* ============================ section 1 =====================================
 * VERBATIM from the donor snes_other.c (readHeader + the snes_loadRom header
 * candidate scan); only the function names changed. Any edit here is a
 * scoring change and needs its own ledger entry + fixture requalification. */

void snes_chipReadHeader(const uint8_t* data, int length, int location, CartHeader* header) {
  // read name, TODO: non-ASCII names?
  for(int i = 0; i < 21; i++) {
    uint8_t ch = data[location + i];
    if(ch >= 0x20 && ch < 0x7f) {
      header->name[i] = ch;
    } else {
      header->name[i] = '.';
    }
  }
  header->name[21] = 0;
  // read rest
  header->speed = data[location + 0x15] >> 4;
  header->type = data[location + 0x15] & 0xf;
  header->coprocessor = data[location + 0x16] >> 4;
  header->chips = data[location + 0x16] & 0xf;
  header->romSize = 0x400 << data[location + 0x17];
  header->ramSize = 0x400 << data[location + 0x18];
  header->region = data[location + 0x19];
  header->maker = data[location + 0x1a];
  header->version = data[location + 0x1b];
  header->checksumComplement = (data[location + 0x1d] << 8) + data[location + 0x1c];
  header->checksum = (data[location + 0x1f] << 8) + data[location + 0x1e];
  // read v3 and/or v2
  header->headerVersion = 1;
  if(header->maker == 0x33) {
    header->headerVersion = 3;
    // maker code
    for(int i = 0; i < 2; i++) {
      uint8_t ch = data[location - 0x10 + i];
      if(ch >= 0x20 && ch < 0x7f) {
        header->makerCode[i] = ch;
      } else {
        header->makerCode[i] = '.';
      }
    }
    header->makerCode[2] = 0;
    // game code
    for(int i = 0; i < 4; i++) {
      uint8_t ch = data[location - 0xe + i];
      if(ch >= 0x20 && ch < 0x7f) {
        header->gameCode[i] = ch;
      } else {
        header->gameCode[i] = '.';
      }
    }
    header->gameCode[4] = 0;
    header->flashSize = 0x400 << data[location - 4];
    header->exRamSize = 0x400 << data[location - 3];
    header->specialVersion = data[location - 2];
    header->exCoprocessor = data[location - 1];
  } else if(data[location + 0x14] == 0) {
    header->headerVersion = 2;
    header->exCoprocessor = data[location - 1];
  }
  // get region
  header->pal = (header->region >= 0x2 && header->region <= 0xc) || header->region == 0x11;
  header->cartType = location < 0x9000 ? 1 : 2;
  if(location > 0x400000) header->cartType = 3;
  // get score
  // TODO: check name, maker/game-codes (if V3) for ASCII, more vectors,
  //   more first opcode, rom-sizes (matches?), type (matches header location?)
  int score = 0;
  score += (header->speed == 2 || header->speed == 3) ? 5 : -4;
  score += (header->type <= 3 || header->type == 5) ? 5 : -2;
  score += (header->coprocessor <= 5 || header->coprocessor >= 0xe) ? 5 : -2;
  score += (header->chips <= 6 || header->chips == 9 || header->chips == 0xa) ? 5 : -2;
  score += (header->region <= 0x14) ? 5 : -2;
  score += (header->checksum + header->checksumComplement == 0xffff) ? 8 : -6;
  uint16_t resetVector = data[location + 0x3c] | (data[location + 0x3d] << 8);
  score += (resetVector >= 0x8000) ? 8 : -20;
  // check first opcode after reset
  int opcodeLoc = location + 0x40 - 0x8000 + (resetVector & 0x7fff);
  uint8_t opcode = 0xff;
  if(opcodeLoc < length) {
    opcode = data[opcodeLoc];
  } else {
    score -= 14;
  }
  if(opcode == 0x78 || opcode == 0x18) {
    // sei, clc (for clc:xce)
    score += 6;
  }
  if(opcode == 0x4c || opcode == 0x5c || opcode == 0x9c) {
    // jmp abs, jml abl, stz abs
    score += 3;
  }
  if(opcode == 0x00 || opcode == 0xff || opcode == 0xdb) {
    // brk, sbc alx, stp
    score -= 6;
  }
  header->score = score;
}

int snes_chipScanHeaders(const uint8_t* data, int length, CartHeader* headers) {
  memset(headers, 0, sizeof(CartHeader) * 6);
  for(int i = 0; i < 6; i++) {
    headers[i].score = -50;
  }
  if(length >= 0x8000) snes_chipReadHeader(data, length, 0x7fc0, &headers[0]); // lorom
  if(length >= 0x8200) snes_chipReadHeader(data, length, 0x81c0, &headers[1]); // lorom + header
  if(length >= 0x10000) snes_chipReadHeader(data, length, 0xffc0, &headers[2]); // hirom
  if(length >= 0x10200) snes_chipReadHeader(data, length, 0x101c0, &headers[3]); // hirom + header
  if(length >= 0x410000) snes_chipReadHeader(data, length, 0x40ffc0, &headers[4]); // exhirom
  if(length >= 0x410200) snes_chipReadHeader(data, length, 0x4101c0, &headers[5]); // exhirom + header
  // see which it is, go backwards to allow picking ExHiROM over HiROM for roms with headers in both spots
  int max = 0;
  int used = 0;
  for(int i = 5; i >= 0; i--) {
    if(headers[i].score > max) {
      max = headers[i].score;
      used = i;
    }
  }
  return used;
}

/* ============================ section 2 =====================================
 * NSRT-compatible identification (reference detection codes; see the C0 plan).
 * ident = ($FFD6 << 8) | $FFD5 at the winning location; discriminators:
 * DSP-4 = type 0x03 + speed 0x30; DSP-3 = type 0x05 + speed 0x30 + maker 0xB2;
 * ST010/ST011 split on $FFD7 == 0x09. Plain carts are exactly $FFD6 in
 * {0x00 ROM, 0x01 ROM+RAM, 0x02 ROM+RAM+BAT}; every unlisted configuration is
 * SNES_CHIP_UNKNOWN (diagnostic refusal upstream, never silent execution). */

bool snes_chipIdentify(const uint8_t* data, int length, SnesChipInfo* out) {
  memset(out, 0, sizeof(*out));
  out->chip = SNES_CHIP_NONE;
  if(data == NULL || length < 0x8000) return false;
  CartHeader headers[6];
  int used = snes_chipScanHeaders(data, length, headers);
  uint32_t loc = kHeaderLoc[used];
  uint8_t romSpeed = data[loc + 0x15];
  uint8_t romType  = data[loc + 0x16];
  uint8_t romSizeB = data[loc + 0x17];
  uint8_t maker    = data[loc + 0x1a];
  uint16_t ident = (uint16_t)(((uint16_t)romType << 8) | romSpeed);
  int chip;
  if(romType == 0x00 || romType == 0x01 || romType == 0x02) {
    chip = SNES_CHIP_NONE;
  } else if(romType == 0x03) {
    chip = (romSpeed == 0x30) ? SNES_CHIP_DSP4 : SNES_CHIP_DSP1;
  } else if(romType == 0x05) {
    if(romSpeed == 0x20) chip = SNES_CHIP_DSP2;
    else if(romSpeed == 0x30 && maker == 0xb2) chip = SNES_CHIP_DSP3;
    else chip = SNES_CHIP_DSP1;
  } else {
    switch(ident) {
      case 0x5535: chip = SNES_CHIP_SRTC; break;
      case 0xf93a: chip = SNES_CHIP_SPC7110_RTC; break;
      case 0xf53a: chip = SNES_CHIP_SPC7110; break;
      case 0x2530: chip = SNES_CHIP_OBC1; break;
      case 0x3423:
      case 0x3523: chip = SNES_CHIP_SA1; break;
      case 0x1320:
      case 0x1420:
      case 0x1520:
      case 0x1a20: chip = SNES_CHIP_GSU; break;
      case 0x4332:
      case 0x4532: chip = SNES_CHIP_SDD1; break;
      case 0xf530: chip = SNES_CHIP_ST018; break;
      case 0xf630: chip = (romSizeB == 0x09) ? SNES_CHIP_ST011 : SNES_CHIP_ST010; break;
      case 0xf320: chip = SNES_CHIP_CX4; break;
      default:     chip = SNES_CHIP_UNKNOWN; break;
    }
  }
  out->chip = chip;
  out->ident = ident;
  out->headerLoc = loc;
  out->cartType = headers[used].cartType;
  out->headered = (uint8_t)(used & 1);
  out->score = headers[used].score;
  return true;
}

const char* snes_chipName(int chip) {
  static const char* const names[SNES_CHIP_ID_COUNT] = {
    "NONE", "DSP-1", "DSP-2", "DSP-3", "DSP-4", "GSU", "SA-1", "S-DD1",
    "SPC7110", "SPC7110+RTC", "S-RTC", "OBC-1", "ST010", "ST011", "ST018",
    "CX4", "UNKNOWN"
  };
  if(chip < 0 || chip >= SNES_CHIP_ID_COUNT) return "INVALID";
  return names[chip];
}
