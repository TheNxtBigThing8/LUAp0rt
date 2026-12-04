/* N64 CONSOLE (EXPERIMENTAL, Claude 2026-11-27) -- the libretro frontend side of the N64 consumer.
 *
 * parallel-n64 (libretro/parallel-n64 0b38167, staged with tools/n64_patch.py) is driven through the plain libretro API.
 * LUAp0rt fixes the core configuration by answering RETRO_ENVIRONMENT_GET_VARIABLE itself (the option menus are not
 * carried, n64_patch.py E5):
 *   CPU      cached interpreter          (no JIT: executable memory is the slot only; the pure interpreter is cut)
 *   RSP      cxd4, every task, LLE        (the LLE profile: no HLE RSP, no HLE display-list translator; n64_cut_lle.c)
 *   RDP      angrylion, synchronous       (software, native resolution; "off" = no worker pool, no threads at all;
 *                                         selected by the core's own autoselect, see N64_OPTIONS)
 *   VI       "Filtered" (the console's own VI filters), overscan off
 *   paks     controller 1 memory pak (saves), 2-4 none; no 64DD
 * Every other key is unanswered, so the core keeps its own defaults. Unknown environment calls are answered 'false'
 * and logged once each, so the hardware log shows anything the core expected and did not get.
 * GPL-2.0-or-later. */
#include "n64_glue.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdbool.h>
#include "libretro.h"

static const struct n64_host *H;
static unsigned g_pixfmt = 0xFFFFFFFFu, g_unanswered;
static struct retro_system_av_info g_av;
static char g_err[160];
static unsigned char g_seen_cmd[128];

static const struct { const char *key, *value; } N64_OPTIONS[] = {
    { "parallel-n64-cpucore",               "cached_interpreter" },
    { "parallel-n64-rspplugin",             "cxd4" },
    /* "parallel-n64-gfxplugin" is deliberately NOT answered: with no OpenGL/Vulkan plugin compiled, libretro.c's parser
     * swallows an explicit "angrylion" (a dangling `if (!strcmp(value, "auto"))` takes the angrylion test as its body),
     * while an unanswered key runs core_settings_autoselect_gfx_plugin(), which picks GFX_ANGRYLION when neither GL nor
     * Vulkan is up -- always the case here. */
    { "parallel-n64-angrylion-multithread", "off" },
    { "parallel-n64-angrylion-vioverlay",   "Filtered" },
    { "parallel-n64-angrylion-overscan",    "disabled" },
    { "parallel-n64-64dd-hardware",         "disabled" },
    { "parallel-n64-pak1",                  "memory" },
    { "parallel-n64-pak2",                  "none" },
    { "parallel-n64-pak3",                  "none" },
    { "parallel-n64-pak4",                  "none" },
    { "parallel-n64-enhanced-hle-audio",    "disabled" },
    { "parallel-n64-aspectratiohint",       "normal" },
    { "parallel-n64-virefresh",             "auto" },
};

/* R2: the RDP worker setting ("off" = synchronous, "1".."4" = that many lanes) is chosen by main.c / the PC harness
 * before load; it overrides the table entry above. */
static const char *g_rdp_threads = "off";
void n64g_set_rdp_threads(const char *v) { g_rdp_threads = v; }
/* R2, PC measurement only (the console never sets it): route audio tasks to the HLE RSP ("hle"); NULL = unanswered,
 * the core's default (audio stays on cxd4, LLE). The console image does not carry the HLE RSP (n64_cut_lle.c). */
static const char *g_audio_rsp;
void n64g_set_audio_rsp(const char *v) { g_audio_rsp = v; }
/* R4: the renderer's internal resolution ("parallel-n64-upscaling", read by libretro.c's update_variables before the
 * renderer starts: angrylion's al_scale). "1" = Native (what the core used while the key was unanswered), "2" = genuine
 * 2x: angrylion rasterises at twice the resolution on both axes and the VI delivers 1280-wide frames. */
static const char *g_upscaling = "1";
void n64g_set_upscaling(unsigned f) { g_upscaling = f == 2u ? "2" : "1"; }

static void glog(const char *fmt, const char *a, unsigned b)
{
    char buf[256];
    snprintf(buf, sizeof buf, fmt, a, b);
    if (H && H->log) H->log(buf);
}

static void core_log(enum retro_log_level level, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    if (level < RETRO_LOG_INFO) return;                    /* debug chatter stays out of the UDP log */
    va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (H && H->log) { H->log("N64 CORE: "); H->log(buf); }
}

static bool env_cb(unsigned cmd, void *data)
{
    unsigned base = cmd & 0xFFFFu;                         /* RETRO_ENVIRONMENT_EXPERIMENTAL / PRIVATE flags stripped */
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *v = (struct retro_variable *)data;
        v->value = NULL;
        if (v->key && !strcmp(v->key, "parallel-n64-angrylion-multithread")) { v->value = g_rdp_threads; return true; }
        if (v->key && g_audio_rsp && !strcmp(v->key, "parallel-n64-send_allist_to_hle_rsp")) { v->value = g_audio_rsp; return true; }
        if (v->key && !strcmp(v->key, "parallel-n64-upscaling")) { v->value = g_upscaling; return true; }
        for (size_t i = 0; v->key && i < sizeof N64_OPTIONS / sizeof N64_OPTIONS[0]; i++)
            if (!strcmp(v->key, N64_OPTIONS[i].key)) { v->value = N64_OPTIONS[i].value; return true; }
        return false;                                      /* the core keeps its own default */
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = false; return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        unsigned f = *(const unsigned *)data;
        g_pixfmt = f;
        return f == RETRO_PIXEL_FORMAT_XRGB8888;            /* the blit takes XRGB8888 only */
    }
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)data)->log = core_log; return true;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = "/temp0/luaport_n64";       /* saves go through the memory API (n64_saves.c), not files */
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:            /* a game changed the AI rate or the VI timing: the audio adapter follows */
        if (data) g_av = *(const struct retro_system_av_info *)data;
        return true;
    case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE: if (data) *(int *)data = 3; return true;   /* asked every frame: video + audio on */
    case RETRO_ENVIRONMENT_GET_CURRENT_SOFTWARE_FRAMEBUFFER: return false;   /* asked every frame: the core keeps its own buffer */
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
    case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
    case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
        return true;                                       /* informational for a frontend; nothing to do */
    default:
        g_unanswered++;
        if (base < sizeof g_seen_cmd && !g_seen_cmd[base]) { g_seen_cmd[base] = 1; glog("N64: environment call %s%u answered false\n", (cmd & RETRO_ENVIRONMENT_EXPERIMENTAL) ? "EXPERIMENTAL|" : "", base); }
        return false;
    }
}

static void video_cb(const void *d, unsigned w, unsigned h, size_t pitch) { if (H && H->video) H->video(d, w, h, pitch); }
static void audio_cb(int16_t l, int16_t r) { int16_t s[2] = { l, r }; if (H && H->audio) H->audio(s, 1); }
static size_t audio_batch_cb(const int16_t *d, size_t f) { return (H && H->audio) ? H->audio(d, f) : f; }
static void poll_cb(void) { if (H && H->poll) H->poll(); }
static int16_t input_cb(unsigned p, unsigned d, unsigned i, unsigned id) { return (H && H->input) ? H->input(p, d, i, id) : 0; }
extern int r_cbutton, l_cbutton, d_cbutton, u_cbutton;     /* libretro.c */

int n64g_init(const struct n64_host *h)
{
    H = h;
    retro_set_environment(env_cb);
    retro_set_video_refresh(video_cb);
    retro_set_audio_sample(audio_cb);
    retro_set_audio_sample_batch(audio_batch_cb);
    retro_set_input_poll(poll_cb);
    retro_set_input_state(input_cb);
    retro_init();
    retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
    /* R1: R2 + face buttons = C buttons (standard mapping's "C buttons mode"). This tree never assigns these four
     * (libretro.c leaves them 0 = RetroPad B, so every C button followed Cross); by face position: Circle (A) = C-Right,
     * Square (Y) = C-Left, Cross (B) = C-Down, Triangle (X) = C-Up. The right stick gives the C buttons as before. */
    r_cbutton = RETRO_DEVICE_ID_JOYPAD_A; l_cbutton = RETRO_DEVICE_ID_JOYPAD_Y;
    d_cbutton = RETRO_DEVICE_ID_JOYPAD_B; u_cbutton = RETRO_DEVICE_ID_JOYPAD_X;
    return 0;
}

int n64g_load(const char *rom_path)
{
    struct retro_game_info gi;
    memset(&gi, 0, sizeof gi);
    gi.path = rom_path;                                    /* need_fullpath: the core reads the file once, into the arena */
    if (!retro_load_game(&gi)) { snprintf(g_err, sizeof g_err, "retro_load_game refused %s", rom_path); return -1; }
    memset(&g_av, 0, sizeof g_av);
    retro_get_system_av_info(&g_av);
    if (g_pixfmt != RETRO_PIXEL_FORMAT_XRGB8888) { snprintf(g_err, sizeof g_err, "pixel format %u (want XRGB8888)", g_pixfmt); return -2; }
    return 0;
}

/* the console path: the ROM is already in the arena (main.c read it from USB); the core copies it once */
int n64g_load_mem(const void *data, size_t size)
{
    struct retro_game_info gi;
    memset(&gi, 0, sizeof gi);
    gi.data = data; gi.size = size;                        /* path NULL: no sidecar search, no VFS */
    if (!retro_load_game(&gi)) { snprintf(g_err, sizeof g_err, "retro_load_game refused the %lu-byte ROM", (unsigned long)size); return -1; }
    memset(&g_av, 0, sizeof g_av);
    retro_get_system_av_info(&g_av);
    if (g_pixfmt != RETRO_PIXEL_FORMAT_XRGB8888) { snprintf(g_err, sizeof g_err, "pixel format %u (want XRGB8888)", g_pixfmt); return -2; }
    return 0;
}

void n64g_run_frame(void) { retro_run(); }
void *n64g_save_data(size_t *size) { if (size) *size = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM); return retro_get_memory_data(RETRO_MEMORY_SAVE_RAM); }
double n64g_fps(void) { return g_av.timing.fps; }
double n64g_sample_rate(void) { return g_av.timing.sample_rate; }
unsigned n64g_pixel_format(void) { return g_pixfmt; }
const char *n64g_last_error(void) { return g_err; }
unsigned n64g_unanswered(void) { return g_unanswered; }
void n64g_unload(void) { retro_unload_game(); retro_deinit(); }
