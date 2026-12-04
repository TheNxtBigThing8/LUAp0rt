#ifndef LUAPORT_AUDIO_EXT_H
#define LUAPORT_AUDIO_EXT_H

/* LUAp0rt G4 -- additions to the runtime audio layer (native/runtime_patch/audio.c).
 *
 * runtime/audio.h (pinned / reference, unchanged) declares the original five
 * entry points. The G4 copy of audio.c keeps every one of them and adds the
 * calls below so that ONE open port can be handed from image to image:
 *
 *   frontend #1 : plat_audio_init()   -> opens the port, records the handle
 *   frontend #1 : plat_audio_detach() -> flush, forget the handle, KEEP IT OPEN
 *   consumer    : plat_audio_adopt(h) -> resolve symbols, take the open handle
 *   consumer    : plat_audio_detach() -> flush, hand it back
 *   frontend #N : plat_audio_adopt(h) ... and at operator exit:
 *   frontend #N : plat_audio_shutdown() -> flush, CLOSE, log the return code
 *
 * Nothing here names a handle it did not receive from an open or a record. */

#include "core.h"

/* Takes over an already-open port without opening one. Resolves the library
 * entry points the same way plat_audio_init() does and then verifies the handle
 * with a NULL output (a wait for completion): NOT_OPENED / INVALID_PORT reject
 * the adoption and the caller opens a fresh port instead. Returns PLAT_AUD_OK,
 * PLAT_AUD_EMODULE / PLAT_AUD_ESYMBOL, or PLAT_AUD_ENOTOPEN (handle rejected). */
int plat_audio_adopt(void *G, void *D, s32 handle);

/* Waits for the grain that is still queued on the port (output with a NULL
 * buffer). Returns the library's return value (0 = drained), or
 * PLAT_AUD_ENOTOPEN when no port is held. Every hand-over calls this so that no
 * image's memory is still being read by the audio server after it returns. */
s32 plat_audio_flush(void);

/* Flushes, then FORGETS the handle without closing it and returns it so the
 * caller can record it for the next image. Returns -1 when no port is held. */
s32 plat_audio_detach(void);

/* The last close / flush return values, verbatim, for the ledger. */
s32 plat_audio_last_close_rc(void);
s32 plat_audio_last_flush_rc(void);

/* 1 when the held handle came from plat_audio_adopt(), 0 when from init. */
int plat_audio_is_adopted(void);

/* DIAGNOSTIC (operator exit only, after plat_audio_shutdown()): opens a port,
 * closes it, opens again, closes again, logging every handle and return code.
 * The two handles being equal proves that a close frees its port in this
 * process; a descending pair reproduces the leak in isolation. Returns 1 when
 * the close demonstrably frees, 0 when it demonstrably does not, negative when
 * the probe could not open at all. Both probe ports are closed before return. */
int plat_audio_close_probe(void);

/* G5: sceAudioOutOutput returns the number of frames queued (>= 0) on success
 * and 0x8026xxxx on failure. The G4 log printed the success value 0x100 as
 * "unknown"; this is the one classification every audio log line now uses. */
static inline int plat_audio_rc_ok(s32 rc) { return rc >= 0; }

/* G5: frontend mixer thread reclaim (native/runtime_patch/audio_mix.c, the
 * controlled copy of the protected apps/guirev2/audio_mix.c). Call after
 * amix_stop(). Returns 0 when the thread was joined, or one of the codes below;
 * a positive value is the scePthreadJoin error verbatim. */
#define AMIX_JOIN_NONE     (-1)   /* no thread was started, or it was joined already */
#define AMIX_JOIN_RUNNING  (-2)   /* amix_stop() did not see `done`: NOT joined, left alone */
#define AMIX_JOIN_NOSYM    (-3)   /* scePthreadJoin unresolved */
int amix_join(void *G, void *D);
int amix_thread_pending(void);    /* 1 while a started mixer thread has not been joined */

#endif
