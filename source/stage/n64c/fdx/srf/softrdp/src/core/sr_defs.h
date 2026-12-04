#ifndef SR_DEFS_H
#define SR_DEFS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/*<C10*/
/* LUAp0rt V1_C10 (staged by v1_c10/n64/tools/c10_softrdp_edits.py): the performance switch. Bit E1 = the exact LOD
 * short-circuit. sr_perf_set_mask / sr_perf_get_mask / sr_perf_counts live in sr_dispatch.c (process-wide: both scale
 * copies share them, like the thread pool); sr_perf_note is the per-thread counter used by the kernel. */
#define SR_PERF_E1 1u
#define SR_PERF_ALL 1u
/*<R2F*//* LUAp0rt R2F (n64_r2f/tools/r2f_edits.py): two exact shortcuts on the same switch. X1 = a lane skips the edge
 * span of a row it does not own (raster.c); X2 = a pass-through blend is not evaluated (stage_back.h). */
#define SR_PERF_X1 2u
#define SR_PERF_X2 4u
#undef SR_PERF_ALL
#define SR_PERF_ALL 7u
#ifdef R2F_X_VERIFY   /* PC verifier only: the blend still runs and its result is compared with its input */
void r2f_x_verify(int identity, uint32_t in, uint32_t out);
void r2f_x_verify_counts(uint64_t *checked, uint64_t *differ);
#endif
/*R2F>*/void sr_perf_set_mask(uint32_t mask);
uint32_t sr_perf_get_mask(void);
void sr_perf_counts(uint64_t *lod_spans, uint64_t *e1_spans);
void sr_perf_note(uint32_t slot, int e1);
/*C10>*/
#define SR_RDRAM_MAX_SIZE (8u * 1024u * 1024u)
#define SR_DMEM_SIZE 0x1000u
#define SR_TMEM_SIZE 0x1000u
#define SR_MAX_COMMAND_WORDS 44u

#ifndef SR_ALWAYS_INLINE   /* LUAp0rt V1_C5 E1: overridable; the console image defines it as plain inline */
#define SR_ALWAYS_INLINE __attribute__((always_inline)) inline
#endif
int sr_render_inline(void);   /* LUAp0rt V1_C5P E5: the platform layer's render mode (1 = on the caller) */
#ifndef SR_HOT_INLINE      /* LUAp0rt V1_C5P E7: the few hottest pixel-path helpers; default as SR_ALWAYS_INLINE */
#define SR_HOT_INLINE SR_ALWAYS_INLINE
#endif

typedef enum sr_result {
    SR_OK = 0,
    SR_ERROR_INVALID_ARGUMENT,
    SR_ERROR_BAD_COMMAND,
    SR_ERROR_UNSUPPORTED
} sr_result;

typedef enum sr_pixel_format {
    SR_PIXEL_FORMAT_RGBA5551 = 0,
    SR_PIXEL_FORMAT_RGBA8888 = 1
} sr_pixel_format;

typedef struct sr_rgba8 {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} sr_rgba8;

/*
 * For sr_update_screen(), pixels/height/stride_pixels are inputs that describe
 * caller-owned storage. width may be zero to accept the VI width. On return,
 * width/height/stride_pixels describe the converted image and valid reports
 * whether pixels were written.
 */
typedef struct sr_framebuffer {
    sr_rgba8 *pixels;
    uint32_t width;
    uint32_t height;
    uint32_t stride_pixels;
    bool valid;
} sr_framebuffer;

#endif
