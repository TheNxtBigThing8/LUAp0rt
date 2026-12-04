/* PSX2X CONSOLE (EXPERIMENTAL, Claude 2026-11-27) -- switch on PCSX-ReARMed psx_gpu's genuine 2x internal rendering.
 * psx_bridge.c is compiled with -Dpsxglue_open_plugins=psx2x_open_plugins (no source edit), so psxb_init() reaches this
 * wrapper between psxglue_video_init() and the plugin open -- the same place the PC proof sets it
 * (experimental/psx2x/tools/psx2x_present.c). gpulib then hands the display callback a 2x buffer (pitch 1024, up to
 * 1024x512) for 16 bpp modes up to 512x256; 480-line interlaced and 24 bpp modes stay native (upstream rule).
 * With PSX2X_RUNTIME_TABLES the three psx_gpu render handler tables are filled here first (tools/psx2x_tables.py):
 * nothing in the renderer runs before the plugins open, so this is before their first use. */
#include "psxcommon.h"
#include "frontend/plugin_lib.h"

int psxglue_open_plugins(void);
#ifdef PSX2X_RUNTIME_TABLES
void psx2x_tables_init_triangle(void);
void psx2x_tables_init_sprite(void);
void psx2x_tables_init_sprite_4x(void);
#endif

int psx2x_open_plugins(void)
{
#ifdef PSX2X_RUNTIME_TABLES
    psx2x_tables_init_triangle();
    psx2x_tables_init_sprite();
    psx2x_tables_init_sprite_4x();
    printf("PS1 RENDER: psx_gpu handler tables built at plugin open (3 x 1024 entries)\n");
#endif
    pl_rearmed_cbs.gpu_neon.enhancement_enable = 1;
    printf("PS1 RENDER: psx_gpu enhancement_enable %d (genuine 2x for 16 bpp modes up to 512x256)\n",
           pl_rearmed_cbs.gpu_neon.enhancement_enable);
    return psxglue_open_plugins();
}
