/* N64 CONSOLE (EXPERIMENTAL, Claude 2026-11-27) -- write-only presentation of the core's XRGB8888 frames.
 * Same rules as the hardware-tested PS1 blit (experimental/zoom1/psx_direct/psx_blit.c, HW1b/HW1c lesson): the PS5
 * framebuffer is write-combined and is NEVER read -- every drawn screen row is written whole from a line buffer.
 * R2: each source line is expanded to its screen row ONCE, then written to every screen row it covers with aligned
 * 16-byte streaming stores when the row is 16-byte aligned and the width a multiple of 4, else word by word. sfence
 * after the last row. The first two frames after a geometry change clear both buffers.
 *
 * R4: two display modes, and pictures up to 2560 x 1152 (genuine 2x rendering delivers 1280-wide frames; R3 cut at
 * 1024 wide and 576 high).
 *   Field class of a picture: h <= 240 / 288 / 480 / 576 / 960 / 1152 lines (960 and 1152 = 2x of interlaced modes).
 *   INTEGER (n64_blit_set_intscale(1), the default): every picture pixel becomes a whole block of sx x sy screen pixels.
 *     sy = 1080 / field class (whole screen lines per picture line, as R1..R3); sx = the whole number nearest the 4:3
 *     width of that frame divided by the picture width, at least 1, as wide as fits. Centred; nothing cropped.
 *     Where R3's 4:3 frame was already a whole multiple of the picture width (640x240 -> 2 x 4 = 1280x960 at 320,60;
 *     320x240; 640x480) the screen is R3's, every pixel; 2x 1280x474 -> 1 x 2 = 1280x948. Where whole factors cannot
 *     keep the 4:3 shape within 25 % (e.g. a 576-line picture: sy 1), or the picture is taller than the screen, that
 *     picture is shown with FIT and the VIEW line says so.
 *   FIT (n64_blit_set_intscale(0)): the 4:3 frame at full screen height, 1440x1080; picture pixels spread over it by
 *     nearest pixel (rows and columns repeat unevenly; no blur, no crop, 4:3 kept).
 * GPL-2.0-or-later. */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <emmintrin.h>

#define N64B_SCR_W 1920
#define N64B_SCR_H 1080
#define N64B_MAX_W 2560
#define N64B_MAX_H 1152
#define N64B_BLACK 0xFF000000u

static int v_w, v_h, v_x0, v_y0, v_dw, v_dh, v_num, v_den, v_clear = 2;
static int v_intreq = 1;         /* the requested mode (set before the first frame) */
static int v_req_seen = -1;      /* the request the current view was computed for */
static int v_int;                /* 1 = the current picture is shown with integer scaling */
static uint16_t v_xmap[N64B_SCR_W];
static uint32_t v_row[N64B_SCR_W] __attribute__((aligned(16)));   /* one expanded screen row */

void n64_blit_set_intscale(int on) { v_intreq = on ? 1 : 0; }
int  n64_blit_intscale(void) { return v_int; }

static void n64b_view(int w, int h)
{
    int fl = h <= 240 ? 240 : h <= 288 ? 288 : h <= 480 ? 480 : h <= 576 ? 576 : h <= 960 ? 960 : 1152;
    const char *why = "";
    v_int = 0; v_req_seen = v_intreq; v_w = w; v_h = h; v_clear = 2;
    if (v_intreq) {
        int sy = N64B_SCR_H / fl, tw = (fl * sy * 4) / 3, sx = 0;
        if (sy > 0 && h * sy <= N64B_SCR_H) {
            sx = (tw + w / 2) / w;                         /* the whole number nearest tw / w */
            if (sx < 1) sx = 1;
            while (sx > 1 && w * sx > N64B_SCR_W) sx--;
            if (w * sx > N64B_SCR_W || 4 * w * sx > 5 * tw || 4 * w * sx < 3 * tw) sx = 0;   /* more than 25 % off 4:3 */
        }
        if (sx) {
            v_int = 1;
            v_dw = w * sx; v_dh = h * sy; v_num = sy; v_den = 1;
            for (int dx = 0; dx < v_dw; dx++) v_xmap[dx] = (uint16_t)(dx / sx);
            v_x0 = (N64B_SCR_W - v_dw) / 2; v_y0 = (N64B_SCR_H - v_dh) / 2;
            printf("N64 VIEW: %dx%d -> %dx%d at %d,%d (integer scaling: %d x %d screen pixels per pixel, %d-line frame), both buffers cleared\n",
                   w, h, v_dw, v_dh, v_x0, v_y0, sx, sy, fl);
            return;
        }
        why = "; integer scaling cannot keep 4:3 for this picture";
    }
    v_dw = 1440;                                           /* FIT: the 4:3 frame at full screen height */
    v_dh = h * N64B_SCR_H / fl;
    if (v_dh > N64B_SCR_H) v_dh = N64B_SCR_H;
    v_num = v_dh; v_den = h;
    for (int dx = 0; dx < v_dw; dx++) v_xmap[dx] = (uint16_t)(dx * w / v_dw);
    v_x0 = (N64B_SCR_W - v_dw) / 2; v_y0 = (N64B_SCR_H - v_dh) / 2;
    printf("N64 VIEW: %dx%d -> %dx%d at %d,%d (fit: the 4:3 frame at full height, %d-line frame%s), both buffers cleared\n",
           w, h, v_dw, v_dh, v_x0, v_y0, fl, why);
}

/* fb: the PS5 framebuffer (written only). src: XRGB8888, pitch in bytes. src NULL = keep the previous picture. */
void n64_blit(uint32_t *fb, const void *src, unsigned w, unsigned h, size_t pitch)
{
    if (!fb || !w || !h) return;
    if (w > N64B_MAX_W) w = N64B_MAX_W;
    if (h > N64B_MAX_H) h = N64B_MAX_H;
    if ((int)w != v_w || (int)h != v_h || v_intreq != v_req_seen) n64b_view((int)w, (int)h);
    if (v_clear > 0) {
        const __m128i k = _mm_set1_epi32((int)N64B_BLACK);
        if (((uintptr_t)fb & 15u) == 0) for (int i = 0; i < N64B_SCR_W * N64B_SCR_H; i += 4) _mm_stream_si128((__m128i *)(fb + i), k);
        else for (int i = 0; i < N64B_SCR_W * N64B_SCR_H; i++) fb[i] = N64B_BLACK;
        v_clear--;
    }
    if (!src) { _mm_sfence(); return; }
    for (unsigned gy = 0; gy < h; gy++) {
        int dy0 = v_y0 + (int)gy * v_num / v_den, dy1 = v_y0 + ((int)gy + 1) * v_num / v_den;
        if (dy1 <= 0 || dy0 >= N64B_SCR_H) continue;
        if (dy0 < 0) dy0 = 0;
        if (dy1 > N64B_SCR_H) dy1 = N64B_SCR_H;
        if (dy1 <= dy0) continue;
        const uint32_t *s = (const uint32_t *)((const uint8_t *)src + (size_t)gy * pitch);
        for (int dx = 0; dx < v_dw; dx++) v_row[dx] = N64B_BLACK | (s[v_xmap[dx]] & 0x00FFFFFFu);
        for (int y = dy0; y < dy1; y++) {                      /* every screen row WRITTEN from v_row; fb is never read */
            uint32_t *row = &fb[y * N64B_SCR_W + v_x0];
            if ((((uintptr_t)row) & 15u) == 0 && (v_dw & 3) == 0)
                for (int dx = 0; dx < v_dw; dx += 4) _mm_stream_si128((__m128i *)(row + dx), _mm_load_si128((const __m128i *)(v_row + dx)));
            else
                for (int dx = 0; dx < v_dw; dx++) row[dx] = v_row[dx];
        }
    }
    _mm_sfence();
}

void n64_blit_view(int *x0, int *y0, int *dw, int *dh) { if (x0) *x0 = v_x0; if (y0) *y0 = v_y0; if (dw) *dw = v_dw; if (dh) *dh = v_dh; }
