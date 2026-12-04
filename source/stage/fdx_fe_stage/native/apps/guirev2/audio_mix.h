#ifndef GUIREV2_AUDIO_MIX_H
#define GUIREV2_AUDIO_MIX_H

/* V2 UI audio: ambient loop + 4 one-shot SFX voices mixed into 256-frame
 * grains for the frozen plat_audio_submit() (which BLOCKS ~5.3 ms per grain
 * once the port's 2-deep queue is full -- audio.h:96-110).
 *
 * The GUI already spends ~10.6 ms of CPU per 16.7 ms frame, so the three
 * blocking submits a frame needs would drop it to 30 FPS. The mixer therefore
 * runs on its OWN THREAD (libkernel scePthreadCreate; the same family the
 * frozen platform.c already uses via scePthreadCancel). The main thread only
 * writes trigger/volume fields; the audio thread mixes and blocks in submit.
 *
 * Fallback: if the thread cannot be created, amix_pump() mixes and submits at
 * most ONE grain per video frame on the main thread (audible underruns, but
 * safe and bounded), and the mode is reported on the UDP log. */

#include "assets.h"

/* FABLE V1 BEGIN F2 sounds: four more sound IDs */
#if defined(GUIREV2_FABLE_V1) && GUIREV2_FABLE_V1
enum { AMIX_SFX_TICK = 0, AMIX_SFX_CONFIRM = 1, AMIX_SFX_BACK = 2, AMIX_SFX_WHOOSH = 3, AMIX_SFX_ENTER = 4, AMIX_SFX_HOME = 5, AMIX_SFX_TOGGLE = 6, AMIX_SFX_EXIT = 7, AMIX_SFX_N = 8 };
#else
/* FABLE V1 END */
enum { AMIX_SFX_TICK = 0, AMIX_SFX_CONFIRM = 1, AMIX_SFX_BACK = 2, AMIX_SFX_WHOOSH = 3, AMIX_SFX_N = 4 };
/* FABLE V1 BEGIN F2 sounds: four more sound IDs (end) */
#endif
/* FABLE V1 END */
enum { AMIX_OFF = 0, AMIX_THREADED = 1, AMIX_MAINTHREAD = 2 };

/* music may be NULL (no ambient). sfx[i] may be NULL. Returns the mode. */
int  amix_start(void *G, void *D, const asset_pcm_t *music, const asset_pcm_t *const sfx[AMIX_SFX_N]);
int  amix_mode(void);

void amix_play(int sfx_id);                 /* main thread; picks a free voice */
void amix_set_music_vol(int v256);          /* 0..256 */
void amix_set_sfx_vol(int v256);
void amix_set_music_mute(int m);
void amix_set_sfx_mute(int m);
int  amix_music_vol(void);
int  amix_sfx_vol(void);
int  amix_music_mute(void);
int  amix_sfx_mute(void);

void amix_pump(void);                       /* main-thread fallback only */
u64  amix_grains(void);                     /* grains mixed so far */

/* Stops the thread (waits up to ~200 ms) and leaves the port for
 * plat_audio_shutdown(). Safe to call in any mode. */
void amix_stop(void *G, void *D);

#endif
