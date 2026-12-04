/* LUAp0rt SNES -- adapters/snes/snes_chip.c  (SNES-C0, LUAp0rt-new adapter)
 *
 * Policy table over the forked core's identification facts (chip_detect.h).
 * C0: SNES_CHIP_NONE continues; EVERYTHING else -- every recognized chip and
 * SNES_CHIP_UNKNOWN -- refuses. A chip id missing from the table fails SAFE
 * (refuse, save class TBD); the host fixture suite asserts every row, so a
 * deleted or corrupted row is caught offline, never discovered on hardware. */
#include <stdint.h>
#include <stdbool.h>

#include "chip_detect.h"
#include "snes_chip.h"
#ifdef LUAPORT_SNES_SA1_ACTIVE
#include "sa1.h"   /* SNES-C1-A2 candidate: sa1_activation_ready() */
#endif
#ifdef LUAPORT_SNES_CHIPS_ACTIVE
#include "chips.h" /* V1_C4: chips_supported() for the snes9x2010 chip boards */

/* V1_C4 chip ACTIVATION POLICY (Claude Opus 5.5, 2026-11-30; operator: "Keep inadequately verified implementations
 * behind controlled activation or refusal policies until sufficiently qualified"). Compiling a chip in is not
 * qualifying it: a chip board continues only when a real cartridge of that BOARD CLASS ran on the V1_C4 core
 * (tests/chip_smoke.sh; matrix in V1_C4_HANDOFF.md section 5d). Measured from the header alone:
 *   Super FX   ROM <= 1 MiB (the GSU-1 class) and no battery     qualified by Star Fox
 *   DSP-1      on a HiROM board                                  qualified by Super Mario Kart
 *   Cx4        (one board class)                                 qualified by Mega Man X2
 *   (SA-1 has its own gate, above it in snes_chip_inspect.)
 * Every other compiled-in board -- Super FX 2 (ROM > 1 MiB) or a battery Super FX board, DSP-1 on LoROM, DSP-2/3/4,
 * OBC1, ST010/011, S-DD1 -- keeps the C0 refusal (-723, the "CHIP ..." screen, clean return) unless the image is built
 * with LUAPORT_SNES_CHIPS_EXPERIMENTAL, which is for test images only and never a release. */
static int v1c4_chip_qualified(int chip, unsigned ident, unsigned char cart_type, unsigned char headered, unsigned len)
{
#ifdef LUAPORT_SNES_CHIPS_EXPERIMENTAL
    (void)ident; (void)cart_type; (void)headered; (void)len;
    return chips_supported(chip);
#else
    unsigned rom = len - (headered ? 512u : 0u), nib = (ident >> 8) & 0xFu;
    int battery = nib == 0x2u || nib == 0x5u || nib == 0x6u || nib == 0x9u || nib == 0xAu;   /* chips.c batteryNibble */
    if (!chips_supported(chip)) return 0;
    switch (chip) {
    case SNES_CHIP_GSU:  return rom <= 0x100000u && !battery;
    case SNES_CHIP_DSP1: return cart_type == 2u;
    case SNES_CHIP_CX4:  return 1;
    default:             return 0;
    }
#endif
}
#endif

struct chip_row {
    int         id;
    unsigned    refuse;      /* C0 disposition                     */
    unsigned    save_class;  /* SNES_CHIP_SAVE_*                   */
};

/* One row per SNES_CHIP_* id. SA-1 keeps the C1-verify wording guard:
 * nothing here claims BW-RAM fits an existing cap. */
static const struct chip_row rows[] = {
    { SNES_CHIP_NONE,        0u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_DSP1,        1u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_DSP2,        1u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_DSP3,        1u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_DSP4,        1u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_GSU,         1u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_SA1,         1u, SNES_CHIP_SAVE_BWRAM_C1_VERIFY },
    { SNES_CHIP_SDD1,        1u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_SPC7110,     1u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_SPC7110_RTC, 1u, SNES_CHIP_SAVE_SRAM_PLUS_RTC   },
    { SNES_CHIP_SRTC,        1u, SNES_CHIP_SAVE_SRAM_PLUS_RTC   },
    { SNES_CHIP_OBC1,        1u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_ST010,       1u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_ST011,       1u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_ST018,       1u, SNES_CHIP_SAVE_ORDINARY        },
    { SNES_CHIP_CX4,         1u, SNES_CHIP_SAVE_NONE            },
    { SNES_CHIP_UNKNOWN,     1u, SNES_CHIP_SAVE_TBD             },
};

static const struct chip_row *find_row(int id)
{
    unsigned i;
    for (i = 0; i < sizeof rows / sizeof rows[0]; i++)
        if (rows[i].id == id) return &rows[i];
    return 0;
}

int snes_chip_inspect(const unsigned char *buf, unsigned len, struct snes_chip_view *v)
{
    SnesChipInfo info;
    const struct chip_row *row;
    bool ok;

    if (!v) return 0;
    v->ident = 0u; v->id = 0u; v->unknown = 0u; v->refuse = 0u;
    v->headered = 0u; v->cart_type = 0u; v->save_class = SNES_CHIP_SAVE_ORDINARY;
    v->name = snes_chipName(SNES_CHIP_NONE);
    if (!buf) return 0;

    ok = snes_chipIdentify(buf, (int)len, &info);
    if (!ok) return 0;

    v->ident     = info.ident;
    v->id        = (unsigned)info.chip;
    v->unknown   = (info.chip == SNES_CHIP_UNKNOWN) ? 1u : 0u;
    v->headered  = info.headered;
    v->cart_type = info.cartType;
    v->name      = snes_chipName(info.chip);

    row = find_row(info.chip);
    if (!row) {                      /* fail SAFE: unknown row = refuse */
        v->refuse = 1u;
        v->save_class = SNES_CHIP_SAVE_TBD;
        return 1;
    }
    v->refuse     = row->refuse;
    v->save_class = row->save_class;
#ifdef LUAPORT_SNES_SA1_ACTIVE
    /* SNES-C1-A2 CANDIDATE ONLY: the table above keeps the C0 disposition.
     * SA-1 (and nothing else) continues only when the linked SA-1 execution
     * machinery reports its complete A2 capability set; otherwise it stays
     * refused (fail closed). Canonical C0 has no such code. */
    if (info.chip == SNES_CHIP_SA1 && v->refuse && sa1_activation_ready())
        v->refuse = 0u;
#endif
#ifdef LUAPORT_SNES_CHIPS_ACTIVE
    /* V1_C4: a chip board of a QUALIFIED class continues (v1c4_chip_qualified, above); every other row keeps its C0
     * disposition (refused, -723). */
    if (v->refuse && info.chip != SNES_CHIP_SA1 &&
        v1c4_chip_qualified(info.chip, info.ident, info.cartType, info.headered, len))
        v->refuse = 0u;
#endif
    return 1;
}

const char *snes_chip_save_name(unsigned save_class)
{
    switch (save_class) {
    case SNES_CHIP_SAVE_ORDINARY:        return "ORDINARY SRAM";
    case SNES_CHIP_SAVE_NONE:            return "NO BATTERY";
    case SNES_CHIP_SAVE_BWRAM_C1_VERIFY: return "BW-RAM (C1 VERIFY)";
    case SNES_CHIP_SAVE_SRAM_PLUS_RTC:   return "SRAM + RTC";
    case SNES_CHIP_SAVE_TBD:             return "TBD";
    default: break;
    }
    return "?";
}
