/* N64 CONSOLE (EXPERIMENTAL, Claude 2026-11-27) -- the libretro frontend side of the N64 consumer, shared unchanged by
 * the console program (main.c) and the PC test harness (tools/n64_host.c). GPL-2.0-or-later (links parallel-n64). */
#ifndef N64_GLUE_H
#define N64_GLUE_H
#include <stddef.h>
#include <stdint.h>

struct n64_host {
    void    (*video)(const void *xrgb8888, unsigned w, unsigned h, size_t pitch);   /* NULL data = duplicate frame */
    size_t  (*audio)(const int16_t *stereo, size_t frames);
    void    (*poll)(void);
    int16_t (*input)(unsigned port, unsigned device, unsigned index, unsigned id);
    void    (*log)(const char *msg);
};

/* the core configuration LUAp0rt fixes (answered to RETRO_ENVIRONMENT_GET_VARIABLE); see n64_glue.c */
int         n64g_init(const struct n64_host *h);          /* retro_set_* + retro_init; 0 on success */
int         n64g_load(const char *rom_path);              /* retro_load_game by path (PC harness: the core reads the file) */
int         n64g_load_mem(const void *data, size_t size); /* retro_load_game from memory (console: no VFS); 0 on success */
void        n64g_run_frame(void);                         /* retro_run: one emulated frame */
void       *n64g_save_data(size_t *size);                 /* the cartridge save block (EEPROM, 4 paks, SRAM, FlashRAM) */
double      n64g_fps(void);
double      n64g_sample_rate(void);
unsigned    n64g_pixel_format(void);                      /* the format the core asked for (1 = XRGB8888) */
const char *n64g_last_error(void);
void        n64g_unload(void);                            /* retro_unload_game + retro_deinit */
void        n64g_set_rdp_threads(const char *v);          /* R2: angrylion lanes, before n64g_load ("off" = synchronous) */
void        n64g_set_audio_rsp(const char *v);            /* R2, PC measurement only: "hle" = audio tasks to the HLE RSP */
void        n64g_set_upscaling(unsigned f);              /* R4: renderer internal resolution, before n64g_load: 1 or 2 */
unsigned    n64g_unanswered(void);                        /* environment calls answered 'false' (logged once each) */

#endif
