/* LUAp0rt PS1 consumer (EXPERIMENTAL) -- the bridge to the PCSX-ReARMed core.
 *
 * Every call into the core lives here, compiled with the core's own include world (LuaPSX's src/libc, src, psx/...),
 * so main.c never mixes the core headers with LUAp0rt's runtime headers. The configuration block is LuaPSX's
 * hardware-proven one (LuaPSX src/main.c, "Config.cycle_multiplier" .. "LoadMcds"), with two LUAp0rt changes:
 *   - the BIOS comes from the LUAp0rt USB layout: <drive>/LUAp0rt/bios/ps1/ps1_bios.bin (the folder and the one name LUAp0rt
 *     Setup would write; the console-model names are also accepted), then bios/psx (the first experimental layout), then the LuaPSX locations; only a file of exactly
 *     524,288 bytes (one PS1 BIOS) is used -- another size is reported and skipped;
 *   - the memory-card paths are per game (psx_saves.c), set after the disc is identified.
 * GPL-2.0-or-later (derived from LuaPSX). */
#include "core.h"
#include "shim.h"
#include <stdio.h>
#include <string.h>

#include "psxcommon.h"
#include "r3000a.h"
#include "plugins.h"
#include "cdrom.h"
#include "cdrom-async.h"
#include "misc.h"
#include "cdriso.h"
#include "sio.h"

#include "psx_bridge.h"

/* LuaPSX src/psxglue.c */
void psxglue_video_init(void);
int  psxglue_open_plugins(void);
void psxglue_close_plugins(void);
int  psxglue_load_disc(const char *path);

/* ps1_bios.bin first: the one name LUAp0rt Setup writes (as gba_bios.bin for GBA), whatever the user's file was called;
   then the console-model names LuaPSX used, plus SCPH-7502 / SCPH-1002 (Europe) */
static const char *const bios_names[] = { "ps1_bios.bin", "scph1001.bin", "scph5501.bin", "scph7001.bin", "scph7002.bin", "scph7502.bin",
                                          "scph1002.bin", "scph5500.bin", "scph5502.bin", "scph101.bin", 0 };
#ifndef PSXB_USB_BIOS_ROOT                              /* the host test points this at a scratch tree; the console build uses the default */
#define PSXB_USB_BIOS_ROOT "/luaport_usb/bios"
#endif
static const char *const bios_dirs[]  = { PSXB_USB_BIOS_ROOT "/ps1", PSXB_USB_BIOS_ROOT "/psx", "/savedata0/bios", "/temp0", 0 };

/* 1 = the file exists and is exactly one PS1 BIOS long (512 KiB); a file of another size is reported and skipped */
static int bios_ok(const char *p)
{
    FILE *f = fopen(p, "rb"); long n = -1;
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) == 0) n = ftell(f);
    fclose(f);
    if (n != 524288L) { printf("PS1: BIOS %s is %ld bytes, not 524288 -- skipped\n", p, n); return 0; }
    return 1;
}

/* HW1b: CD progress record. The link wraps cdra_readTrack (-Wl,--wrap=cdra_readTrack): every sector the core asks for is
   counted here, so the session log shows whether a game streams on (the window moves) or re-reads a few sectors (a retry
   loop like HW1's Castlevania stall). m:s:f arrive as binary (cdrom.c ReadTrack). */
static unsigned cd_reads, cd_lo = ~0u, cd_hi;
int __real_cdra_readTrack(const unsigned char *time);
int __wrap_cdra_readTrack(const unsigned char *time)
{
    unsigned lba = (unsigned)time[0] * 4500u + (unsigned)time[1] * 75u + time[2];
    cd_reads++;
    if (lba < cd_lo) cd_lo = lba;
    if (lba > cd_hi) cd_hi = lba;
    return __real_cdra_readTrack(time);
}

void psxb_cd_window(unsigned *reads, unsigned *lo, unsigned *hi)
{
    *reads = cd_reads; *lo = cd_lo == ~0u ? 0u : cd_lo; *hi = cd_hi;
    cd_reads = 0; cd_lo = ~0u; cd_hi = 0;
}

int psxb_configure(int allow_hle, char *bios_used, unsigned cap)
{
    int found = 0;
    Config.cycle_multiplier = CYCLE_MULT_DEFAULT;   /* 175: a zero multiplier never advances the cycle counter (LuaPSX note) */
    Config.TurboCD = 0;                             /* HW1b: normal drive timing. LuaPSX's 1 (skip drive delays) left Castlevania
                                                       SotN re-reading LBA 25027-25037 forever at "Now Loading" (HW1 hardware
                                                       session; reproduced on the PC; with 0 it streams into the Prologue)     */
    Config.Cpu = CPU_INTERPRETER;                   /* no dynarec: the JIT pool is <= 768 KB (LuaPSX measurement)         */
    Config.PsxAuto = 1;
    Config.Xa = 0;
    Config.Cdda = 0;
    strcpy(Config.Gpu, "builtin_gpu");
    strcpy(Config.Spu, "builtin_spu");
    strcpy(Config.PluginsDir, ".");
    if (bios_used && cap) bios_used[0] = 0;
    for (int d = 0; bios_dirs[d] && !found; d++)
        for (int n = 0; bios_names[n] && !found; n++) {
            char p[160];
            snprintf(p, sizeof p, "%s/%s", bios_dirs[d], bios_names[n]);
            if (bios_ok(p)) {
                strcpy(Config.BiosDir, bios_dirs[d]);
                for (int r = 0; r < PSX_REGION_COUNT; r++) strcpy(Config.Bios[r], bios_names[n]);
                if (bios_used && cap) snprintf(bios_used, cap, "%s", p);
                found = 1;
            }
        }
    Config.HLE = found ? 0 : (allow_hle ? 1 : 0);    /* no BIOS: the core's HLE BIOS (psxbios.c), lower compatibility */
    if (!found && !allow_hle) return PSXB_NO_BIOS;
    return found ? PSXB_OK : PSXB_HLE;
}

int psxb_init(void)
{
    if (EmuInit() != 0) return -1;
    psxglue_video_init();
    if (LoadPlugins() != 0) return -2;
    if (psxglue_open_plugins() != 0) return -3;
    return 0;
}

int psxb_load_disc(const char *path) { return psxglue_load_disc(path); }

const char *psxb_disc_id(void) { return CdromId; }      /* e.g. "SLUS00594"; set by CheckCdrom() */

void psxb_set_cards(const char *card1, const char *card2)
{
    snprintf(Config.Mcd1, sizeof Config.Mcd1, "%s", card1);
    snprintf(Config.Mcd2, sizeof Config.Mcd2, "%s", card2);
    LoadMcds(Config.Mcd1, Config.Mcd2);                 /* LoadMcd formats a missing card file (128 KB) */
    printf("psx: cards %s (%s), %s (%s)\n", Config.Mcd1, McdDisable[0] ? "disabled" : "ready", Config.Mcd2, McdDisable[1] ? "disabled" : "ready");
}

void psxb_run_frame(void)
{
    psxRegs.stop = 0;                                   /* pl_frame_limit() sets stop at VBlankStart: one Execute() = one frame */
    psxCpu->Execute(&psxRegs);
}

int  psxb_region_pal(void) { return Config.PsxType == PSX_TYPE_PAL; }

void psxb_shutdown(void)
{
    psxglue_close_plugins();
    ReleasePlugins();
}
